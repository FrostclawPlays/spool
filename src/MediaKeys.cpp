#include "MediaKeys.h"

#include <QByteArray>
#include <QCoreApplication>

#include <windows.h>

namespace {

struct Key {
    UINT virtualKey;
    int id;
};

// Hotkey ids are per thread. These stay clear of small numbers that a library
// might use for its own.
constexpr int kIdBase = 0x5350;

constexpr Key kKeys[] = {
    {VK_MEDIA_PLAY_PAUSE, kIdBase + 1},
    {VK_MEDIA_STOP, kIdBase + 2},
    {VK_MEDIA_NEXT_TRACK, kIdBase + 3},
    {VK_MEDIA_PREV_TRACK, kIdBase + 4},
};

} // namespace

MediaKeys::MediaKeys(QObject *parent)
    : QObject(parent)
{
}

MediaKeys::~MediaKeys()
{
    setActive(false);
}

void MediaKeys::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;

    if (active) {
        QCoreApplication::instance()->installNativeEventFilter(this);
        for (const Key &key : kKeys) {
            // The thread's own hotkeys: the message comes to the thread that registers
            // them, which is the one that runs the window. A key that another program
            // holds fails here and stays with that program.
            RegisterHotKey(nullptr, key.id, MOD_NOREPEAT, key.virtualKey);
        }
    } else {
        for (const Key &key : kKeys)
            UnregisterHotKey(nullptr, key.id);
        if (QCoreApplication *application = QCoreApplication::instance())
            application->removeNativeEventFilter(this);
    }
}

bool MediaKeys::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *)
{
    if (eventType != "windows_generic_MSG")
        return false;
    const MSG *msg = static_cast<const MSG *>(message);
    if (msg->message != WM_HOTKEY)
        return false;

    switch (static_cast<int>(msg->wParam)) {
    case kIdBase + 1: emit playPause(); return true;
    case kIdBase + 2: emit stop(); return true;
    case kIdBase + 3: emit next(); return true;
    case kIdBase + 4: emit previous(); return true;
    default: break;
    }
    return false;
}
