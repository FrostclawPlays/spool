#pragma once

#include <QObject>
#include <QString>

class QEvent;
class QWindow;

// The two things Qt does not offer on Wayland, both asked of the compositor
// directly:
//
//   idle-inhibit    keeps the screen awake while the window shows video, for
//                   compositors that have no D-Bus screen saver service (sway,
//                   Hyprland, river, labwc, and other wlroots-based ones)
//   xdg-activation  focuses the window with the token a launcher handed to a
//                   later launch, which is how a compositor knows that the
//                   request comes from something the person just did
//
// The bridge shares Qt's connection to the compositor and keeps its own event
// queue, so it never takes events away from Qt. It exists only when Spool was
// built with Wayland support, runs on Wayland, and the compositor answered.
// Otherwise create() returns nullptr and nothing else here is used.
class WaylandBridge : public QObject
{
    Q_OBJECT

public:
    // Once, after QApplication exists and before the window does. Waits at most a
    // second for the compositor's list of services. Delete it before QApplication.
    static WaylandBridge *create(QObject *parent = nullptr);

    // The bridge create() made, or nullptr.
    static WaylandBridge *instance();

    ~WaylandBridge() override;

    bool canInhibit() const; // the compositor offers zwp_idle_inhibit_manager_v1
    bool canActivate() const; // the compositor offers xdg_activation_v1

    // The top-level window whose surface is used. It can be called again after the
    // window is shown. Qt may replace the surface, or the window behind it, and the
    // bridge follows.
    void attach(QWindow *window);

    // Keep the screen awake while the attached window is visible. Takes effect as
    // soon as the window has a surface.
    void setInhibit(bool on);

    // An inhibitor exists on the window's current surface.
    bool isInhibiting() const;

    // Asks the compositor to activate the attached window with a launcher's token.
    // True when the request was sent, which says nothing about the compositor's answer.
    bool activate(const QString &token);

    struct Private; // the compositor connection's state, defined in the .cpp file

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit WaylandBridge(QObject *parent);
    void bindNative();
    void applyInhibit();
    void dropInhibitor();

    Private *d = nullptr;
};
