#include "IdleInhibitor.h"

#include <QTimer>

#include <windows.h>

namespace {
constexpr int kReleaseDelayMs = 1000;
}

IdleInhibitor::IdleInhibitor(QObject *parent)
    : QObject(parent)
{
    m_releaseTimer = new QTimer(this);
    m_releaseTimer->setSingleShot(true);
    m_releaseTimer->setInterval(kReleaseDelayMs);
    connect(m_releaseTimer, &QTimer::timeout, this, &IdleInhibitor::release);
}

IdleInhibitor::~IdleInhibitor()
{
    release();
}

// The execution state belongs to the thread that sets it. Every call here comes
// from the window's thread, including the timer, so one thread sets and clears it.
void IdleInhibitor::setActive(bool active)
{
    if (active) {
        m_releaseTimer->stop();
        if (m_held)
            return;
        // ES_CONTINUOUS keeps the flags until this thread clears them or ends.
        // ES_DISPLAY_REQUIRED stops the display from turning off and the screen
        // saver from starting. ES_SYSTEM_REQUIRED stops the sleep timer.
        if (SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) == 0) {
            if (!m_reportedUnavailable) {
                m_reportedUnavailable = true;
                emit unavailable();
            }
            return;
        }
        m_held = true;
        return;
    }

    if (m_held && !m_releaseTimer->isActive())
        m_releaseTimer->start();
}

void IdleInhibitor::release()
{
    if (!m_held)
        return;
    m_held = false;
    SetThreadExecutionState(ES_CONTINUOUS);
}
