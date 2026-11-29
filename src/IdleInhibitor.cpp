#include "IdleInhibitor.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QTimer>

namespace {

struct Backend
{
    const char *service;
    const char *path;
    const char *interface;
    const char *inhibit;
    const char *uninhibit;
    bool sessionManager; // GNOME's Inhibit takes more arguments
};

// KDE answers on both object paths of org.freedesktop.ScreenSaver. The second path
// is the older one, which some desktops still use.
constexpr Backend kBackends[] = {
    {"org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver",
     "Inhibit", "UnInhibit", false},
    {"org.freedesktop.ScreenSaver", "/ScreenSaver", "org.freedesktop.ScreenSaver", "Inhibit",
     "UnInhibit", false},
    {"org.gnome.SessionManager", "/org/gnome/SessionManager", "org.gnome.SessionManager",
     "Inhibit", "Uninhibit", true},
};
constexpr int kBackendCount = static_cast<int>(sizeof(kBackends) / sizeof(kBackends[0]));
// After the D-Bus services comes the compositor's own protocol.
constexpr int kWaylandBackend = kBackendCount;

// GNOME's flag for "idle": the session is kept from going idle, which also keeps the
// screen from blanking and locking.
constexpr unsigned kGnomeInhibitIdle = 8;

constexpr int kCallTimeoutMs = 5000;
constexpr int kReleaseDelayMs = 1000;

QDBusMessage inhibitMessage(const Backend &backend)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QLatin1String(backend.service), QLatin1String(backend.path),
        QLatin1String(backend.interface), QLatin1String(backend.inhibit));
    const QString reason = QCoreApplication::translate("IdleInhibitor", "Playing video");
    if (backend.sessionManager) {
        // application id, window id (0 for none), reason, flags
        message << QStringLiteral("spool") << 0u << reason << kGnomeInhibitIdle;
    } else {
        // application name, reason
        message << QStringLiteral("Spool") << reason;
    }
    return message;
}

QDBusMessage uninhibitMessage(const Backend &backend, unsigned cookie)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        QLatin1String(backend.service), QLatin1String(backend.path),
        QLatin1String(backend.interface), QLatin1String(backend.uninhibit));
    message << cookie;
    return message;
}

} // namespace

IdleInhibitor::IdleInhibitor(QObject *parent)
    : QObject(parent)
{
    m_releaseTimer = new QTimer(this);
    m_releaseTimer->setSingleShot(true);
    m_releaseTimer->setInterval(kReleaseDelayMs);
    connect(m_releaseTimer, &QTimer::timeout, this, [this] {
        m_wanted = false;
        release();
    });
}

IdleInhibitor::~IdleInhibitor()
{
    // The request is also dropped when the connection closes. Giving it back here
    // keeps a desktop that does not watch the connection from holding on to it.
    if (m_state == State::Held && m_backend == kWaylandBackend) {
        if (m_wayland)
            m_wayland->setInhibit(false);
    } else if (m_state == State::Held && m_backend >= 0) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected())
            bus.call(uninhibitMessage(kBackends[m_backend], m_cookie), QDBus::Block, 500);
    }
}

void IdleInhibitor::setActive(bool active)
{
    if (active) {
        m_releaseTimer->stop();
        if (m_wanted)
            return;
        m_wanted = true;
        if (m_state == State::Idle)
            request(0);
        return;
    }

    if (!m_wanted)
        return;
    if (m_state == State::Idle) {
        m_wanted = false; // nothing is held, so there is nothing to wait for
        return;
    }
    if (!m_releaseTimer->isActive())
        m_releaseTimer->start();
}

// The compositor takes the request at once, or the bridge says it cannot.
bool IdleInhibitor::requestWayland()
{
    if (!m_wayland || !m_wayland->canInhibit())
        return false;
    m_backend = kWaylandBackend;
    m_state = State::Held;
    m_wayland->setInhibit(true);
    return true;
}

void IdleInhibitor::request(int backend)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        // No session bus: nothing to ask there, and nothing to report when the
        // compositor cannot take the request either.
        if (!requestWayland())
            m_state = State::Idle;
        return;
    }

    m_state = State::Requesting;
    m_backend = backend;
    auto *watcher = new QDBusPendingCallWatcher(
        bus.asyncCall(inhibitMessage(kBackends[backend]), kCallTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, backend](QDBusPendingCallWatcher *done) {
        done->deleteLater();
        const QDBusPendingReply<unsigned> reply = *done;
        if (reply.isError() || reply.count() < 1)
            onReply(backend, QVariant(), true);
        else
            onReply(backend, reply.value(), false);
    });
}

void IdleInhibitor::onReply(int backend, const QVariant &cookie, bool failed)
{
    if (m_state != State::Requesting || backend != m_backend)
        return;

    if (failed) {
        if (m_wanted && backend + 1 < kBackendCount) {
            request(backend + 1);
            return;
        }
        if (m_wanted && requestWayland())
            return;
        m_state = State::Idle;
        if (m_wanted && !m_reportedUnavailable) {
            m_reportedUnavailable = true;
            emit unavailable();
        }
        return;
    }

    const unsigned value = cookie.toUInt();
    if (!m_wanted) {
        // Playback stopped while the request was on its way.
        QDBusConnection::sessionBus().asyncCall(uninhibitMessage(kBackends[backend], value), kCallTimeoutMs);
        m_state = State::Idle;
        return;
    }

    m_cookie = value;
    m_state = State::Held;
    m_lostService = false;

    // A desktop service that restarts forgets the request, so it is made again.
    if (!m_watcher) {
        m_watcher = new QDBusServiceWatcher(this);
        m_watcher->setConnection(QDBusConnection::sessionBus());
        m_watcher->setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
        connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &IdleInhibitor::onOwnerChanged);
    }
    m_watcher->setWatchedServices({QLatin1String(kBackends[backend].service)});
}

void IdleInhibitor::release()
{
    if (m_state != State::Held) {
        // Requesting: the reply handler gives the request back, as nothing is wanted.
        return;
    }
    if (m_backend == kWaylandBackend) {
        if (m_wayland)
            m_wayland->setInhibit(false);
        m_state = State::Idle;
        return;
    }
    QDBusConnection::sessionBus().asyncCall(uninhibitMessage(kBackends[m_backend], m_cookie), kCallTimeoutMs);
    m_state = State::Idle;
}

void IdleInhibitor::onOwnerChanged(const QString &service, const QString &, const QString &newOwner)
{
    if (m_backend < 0 || m_backend >= kBackendCount || service != QLatin1String(kBackends[m_backend].service))
        return;
    if (m_state == State::Held) {
        m_state = State::Idle; // the old service took the request with it
        m_lostService = true;
    }
    if (m_lostService && !newOwner.isEmpty()) {
        m_lostService = false;
        if (m_wanted)
            request(0);
    }
}
