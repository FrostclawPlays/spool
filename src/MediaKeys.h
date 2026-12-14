#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>

// The media keys of a keyboard (Play/Pause, Stop, Next, Previous) on Windows.
//
// Windows hands a media key to the program that is in the foreground, and to the
// program that registered the key as a hotkey. A player that wants the keys while
// another window has the focus has to register them, which is what this does.
// Windows gives each key to one program at a time. If another player already has a
// key, the registration fails and that key stays with the other player.
//
// The keys are taken only while Spool has a file open, so an idle Spool does not
// keep them from the player that is in use.
class MediaKeys : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    explicit MediaKeys(QObject *parent = nullptr);
    ~MediaKeys() override;

    // true: register the keys. false: give them back.
    void setActive(bool active);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

signals:
    void playPause();
    void stop();
    void next();
    void previous();

private:
    bool m_active = false;
};
