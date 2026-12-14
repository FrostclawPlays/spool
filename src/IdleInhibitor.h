#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include "WaylandBridge.h"

class QDBusServiceWatcher;
class QTimer;

// Keeps the screen saver, screen blanking, and automatic locking off while it is
// asked to.
//
// Windows: SetThreadExecutionState tells the system that the display and the
// system are in use. Windows drops the request when the program ends, so a crash
// does not leave the screen awake for good (IdleInhibitorWin.cpp).
//
// Linux: an inhibit request goes to the desktop over the D-Bus session bus. Two
// services are tried in turn, because desktops differ:
//
//   org.freedesktop.ScreenSaver  (KDE Plasma, Xfce, Cinnamon, MATE, LXQt, and others)
//   org.gnome.SessionManager     (GNOME)
//
// When no service takes the request, or there is no session bus, the compositor's
// own idle-inhibit protocol is used instead, if WaylandBridge has it. That is the
// way for sway, Hyprland, and other compositors without a D-Bus screen saver
// service. A desktop that answers on D-Bus keeps getting its request there, so what
// worked before keeps working. The protocol holds while the window is visible, so
// a minimized window lets the screen idle.
//
// Nothing here blocks the window: every call is asynchronous, so a desktop service
// that is slow to answer cannot freeze playback. Both services drop a request when
// the program that made it leaves the bus, and the compositor drops an inhibitor
// when the program leaves, so a crash does not leave the screen awake for good.
class IdleInhibitor : public QObject
{
    Q_OBJECT

public:
    explicit IdleInhibitor(QObject *parent = nullptr);
    ~IdleInhibitor() override;

    // true: keep the screen awake. false: allow the screen saver again. Taking the
    // request is immediate. Giving it back waits one second, so that a short pause
    // or a change of file does not release it and take it again.
    void setActive(bool active);

#ifndef Q_OS_WIN
    // The compositor's own protocol, used when D-Bus has no service for the request.
    // The bridge must outlive this object, or be deleted first.
    void setWaylandBridge(WaylandBridge *bridge) { m_wayland = bridge; }
#endif

signals:
    // The system refused the request. On Linux: no D-Bus service accepted it and the
    // compositor has no protocol for it either. Sent once.
    void unavailable();

private:
#ifdef Q_OS_WIN
    void release();

    QTimer *m_releaseTimer = nullptr;
    bool m_held = false;
    bool m_reportedUnavailable = false;
#else
    enum class State { Idle, Requesting, Held };

    void request(int backend);
    bool requestWayland();
    void onReply(int backend, const QVariant &cookieOrError, bool failed);
    void release();
    void onOwnerChanged(const QString &service, const QString &oldOwner, const QString &newOwner);

    QTimer *m_releaseTimer = nullptr;
    QDBusServiceWatcher *m_watcher = nullptr;
    State m_state = State::Idle;
    bool m_wanted = false;       // the caller wants the screen kept awake
    bool m_lostService = false;  // the service that held the request left the bus
    bool m_reportedUnavailable = false;
    int m_backend = -1;          // the service in use or being tried, or the compositor's protocol
    QPointer<WaylandBridge> m_wayland;
    unsigned m_cookie = 0;
#endif
};
