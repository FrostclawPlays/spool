#include "WaylandBridge.h"

#ifdef SPOOL_HAS_WAYLAND

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QThread>
#include <QWindow>

#include <QtGui/qpa/qplatformwindow_p.h>

#include <wayland-client.h>

#include "idle-inhibit-unstable-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"

#include <cstring>

namespace {

constexpr int kSetupTimeoutMs = 1000;
constexpr qsizetype kMaxTokenBytes = 4096;

using WaylandWindow = QNativeInterface::Private::QWaylandWindow;

WaylandBridge *s_instance = nullptr;

} // namespace

struct WaylandBridge::Private
{
    wl_display *display = nullptr;
    wl_event_queue *queue = nullptr; // ours, so that Qt's events stay with Qt
    wl_registry *registry = nullptr;
    wl_callback *sync = nullptr;
    bool synced = false;

    zwp_idle_inhibit_manager_v1 *idleManager = nullptr;
    xdg_activation_v1 *activation = nullptr;

    zwp_idle_inhibitor_v1 *inhibitor = nullptr;
    wl_surface *inhibitedSurface = nullptr;
    bool wantInhibit = false;

    QPointer<QWindow> window;
    QMetaObject::Connection surfaceCreated;
    QMetaObject::Connection surfaceDestroyed;

    wl_surface *currentSurface() const
    {
        QWindow *target = window;
        if (!target)
            return nullptr;
        auto *native = target->nativeInterface<WaylandWindow>();
        return native ? native->surface() : nullptr;
    }

    // Requests wait in a buffer until they are flushed. Qt flushes now and then,
    // and a request should not wait for that. A full socket is left to Qt's flush.
    void flush() { wl_display_flush(display); }
};

namespace {

void onGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t)
{
    auto *d = static_cast<WaylandBridge::Private *>(data);
    if (!d->idleManager && std::strcmp(interface, zwp_idle_inhibit_manager_v1_interface.name) == 0) {
        d->idleManager = static_cast<zwp_idle_inhibit_manager_v1 *>(
            wl_registry_bind(registry, name, &zwp_idle_inhibit_manager_v1_interface, 1));
    } else if (!d->activation && std::strcmp(interface, xdg_activation_v1_interface.name) == 0) {
        d->activation = static_cast<xdg_activation_v1 *>(
            wl_registry_bind(registry, name, &xdg_activation_v1_interface, 1));
    }
}

void onGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener kRegistryListener = {onGlobal, onGlobalRemove};

void onSync(void *data, wl_callback *callback, uint32_t)
{
    auto *d = static_cast<WaylandBridge::Private *>(data);
    d->synced = true;
    d->sync = nullptr;
    wl_callback_destroy(callback);
}

const wl_callback_listener kSyncListener = {onSync};

} // namespace

WaylandBridge *WaylandBridge::create(QObject *parent)
{
    if (s_instance)
        return s_instance;
    if (qEnvironmentVariableIsSet("SPOOL_NO_WAYLAND") || !qGuiApp)
        return nullptr;
    auto *native = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!native || !native->display())
        return nullptr;

    auto *bridge = new WaylandBridge(parent);
    bridge->d->display = native->display();
    Private *d = bridge->d;

    // The registry and a sync request go through a wrapper of Qt's display that
    // uses our queue. The compositor answers in order, so every service it offers
    // has been announced by the time the sync request comes back.
    d->queue = wl_display_create_queue(d->display);
    auto *wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(d->display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), d->queue);
    d->registry = wl_display_get_registry(wrapper);
    wl_registry_add_listener(d->registry, &kRegistryListener, d);
    d->sync = wl_display_sync(wrapper);
    wl_callback_add_listener(d->sync, &kSyncListener, d);
    wl_proxy_wrapper_destroy(wrapper);
    d->flush();

    // Qt's own thread or event loop reads the socket and hands our events to our
    // queue, so reading here too would take events that belong to Qt. This only
    // looks at what has arrived.
    QElapsedTimer clock;
    clock.start();
    while (!d->synced && clock.elapsed() < kSetupTimeoutMs) {
        wl_display_dispatch_queue_pending(d->display, d->queue);
        if (d->synced)
            break;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }

    if (d->registry) {
        wl_registry_destroy(d->registry); // later announcements are not needed
        d->registry = nullptr;
    }
    if (!d->synced || (!d->idleManager && !d->activation)) {
        delete bridge;
        return nullptr;
    }
    s_instance = bridge;
    return bridge;
}

WaylandBridge *WaylandBridge::instance()
{
    return s_instance;
}

WaylandBridge::WaylandBridge(QObject *parent)
    : QObject(parent)
    , d(new Private)
{
}

WaylandBridge::~WaylandBridge()
{
    if (s_instance == this)
        s_instance = nullptr;
    dropInhibitor();
    if (d->sync)
        wl_callback_destroy(d->sync);
    if (d->registry)
        wl_registry_destroy(d->registry);
    if (d->idleManager)
        zwp_idle_inhibit_manager_v1_destroy(d->idleManager);
    if (d->activation)
        xdg_activation_v1_destroy(d->activation);
    if (d->queue)
        wl_event_queue_destroy(d->queue);
    if (d->display)
        d->flush();
    delete d;
}

bool WaylandBridge::canInhibit() const
{
    return d->idleManager != nullptr;
}

bool WaylandBridge::canActivate() const
{
    return d->activation != nullptr;
}

void WaylandBridge::attach(QWindow *window)
{
    if (window != d->window.data()) {
        if (d->window)
            d->window->removeEventFilter(this);
        d->window = window;
        if (window)
            window->installEventFilter(this);
        dropInhibitor();
    }
    bindNative();
}

// Follows the surface of the window's current platform window. Qt can make a new
// surface for the same platform window, and a new platform window for the same
// QWindow, so both are watched.
void WaylandBridge::bindNative()
{
    QObject::disconnect(d->surfaceCreated);
    QObject::disconnect(d->surfaceDestroyed);
    QWindow *window = d->window;
    if (auto *native = window ? window->nativeInterface<WaylandWindow>() : nullptr) {
        d->surfaceCreated = connect(native, &WaylandWindow::surfaceCreated, this, [this] { applyInhibit(); });
        d->surfaceDestroyed = connect(native, &WaylandWindow::surfaceDestroyed, this, [this] { dropInhibitor(); });
    }
    applyInhibit();
}

bool WaylandBridge::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == d->window.data() && event->type() == QEvent::PlatformSurface) {
        switch (static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType()) {
        case QPlatformSurfaceEvent::SurfaceCreated:
            bindNative();
            break;
        case QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed:
            dropInhibitor();
            QObject::disconnect(d->surfaceCreated);
            QObject::disconnect(d->surfaceDestroyed);
            break;
        }
    }
    return false;
}

void WaylandBridge::setInhibit(bool on)
{
    d->wantInhibit = on;
    applyInhibit();
}

bool WaylandBridge::isInhibiting() const
{
    return d->inhibitor != nullptr;
}

void WaylandBridge::applyInhibit()
{
    wl_surface *surface = d->wantInhibit && d->idleManager ? d->currentSurface() : nullptr;
    if (!surface) {
        dropInhibitor();
        return;
    }
    if (d->inhibitor && d->inhibitedSurface == surface)
        return;
    dropInhibitor();
    d->inhibitor = zwp_idle_inhibit_manager_v1_create_inhibitor(d->idleManager, surface);
    d->inhibitedSurface = surface;
    d->flush();
}

void WaylandBridge::dropInhibitor()
{
    if (!d->inhibitor)
        return;
    zwp_idle_inhibitor_v1_destroy(d->inhibitor);
    d->inhibitor = nullptr;
    d->inhibitedSurface = nullptr;
    d->flush();
}

bool WaylandBridge::activate(const QString &token)
{
    wl_surface *surface = d->currentSurface();
    const QByteArray bytes = token.toUtf8();
    if (!d->activation || !surface || bytes.isEmpty() || bytes.size() > kMaxTokenBytes
        || bytes.contains('\0'))
        return false;
    xdg_activation_v1_activate(d->activation, bytes.constData(), surface);
    d->flush();
    return true;
}

#else // built without Wayland support: nothing to talk to

WaylandBridge *WaylandBridge::create(QObject *) { return nullptr; }
WaylandBridge *WaylandBridge::instance() { return nullptr; }
WaylandBridge::WaylandBridge(QObject *parent) : QObject(parent) {}
WaylandBridge::~WaylandBridge() = default;
bool WaylandBridge::canInhibit() const { return false; }
bool WaylandBridge::canActivate() const { return false; }
void WaylandBridge::attach(QWindow *) {}
bool WaylandBridge::eventFilter(QObject *, QEvent *) { return false; }
void WaylandBridge::bindNative() {}
void WaylandBridge::setInhibit(bool) {}
bool WaylandBridge::isInhibiting() const { return false; }
bool WaylandBridge::activate(const QString &) { return false; }
void WaylandBridge::applyInhibit() {}
void WaylandBridge::dropInhibitor() {}

#endif
