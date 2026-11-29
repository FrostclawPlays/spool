#pragma once

#include <QColor>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QRegion>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QVector>

#include <algorithm>

// A QSlider that jumps to the clicked position instead of paging toward it.
// It can also draw a thin tick at each chapter start and the A-B loop.
// Clicking the handle still starts a normal drag.
class SeekSlider : public QSlider
{
public:
    using QSlider::QSlider;

    // Chapter start positions in the slider's own units (milliseconds).
    void setChapterMarks(const QVector<int> &marks)
    {
        if (marks == m_marks)
            return;
        m_marks = marks;
        update();
    }

    // A-B loop points in the slider's units. A negative value means "not set".
    // With both set the stretch between them is highlighted.
    void setLoopRange(int a, int b)
    {
        if (a == m_loopA && b == m_loopB)
            return;
        m_loopA = a;
        m_loopB = b;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QSlider::paintEvent(event);
        const bool hasLoop = m_loopA >= 0 || m_loopB >= 0;
        if ((m_marks.isEmpty() && !hasLoop) || maximum() <= minimum())
            return;

        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderGroove, this);
        const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderHandle, this);
        const int span = groove.width() - handle.width();
        if (span <= 0)
            return;

        const auto positionOf = [&](int value) {
            const int clamped = std::clamp(value, minimum(), maximum());
            return groove.x() + handle.width() / 2
                   + QStyle::sliderPositionFromValue(minimum(), maximum(), clamped, span,
                                                     option.upsideDown);
        };

        QPainter painter(this);
        // Nothing is drawn over the handle, so it stays clean while it sits on a mark.
        painter.setClipRegion(QRegion(rect()).subtracted(QRegion(handle)));
        const int middle = groove.center().y();

        if (m_loopA >= 0 && m_loopB >= 0) {
            QColor band = loopColor();
            band.setAlpha(110);
            const int left = positionOf(std::min(m_loopA, m_loopB));
            const int right = positionOf(std::max(m_loopA, m_loopB));
            painter.fillRect(QRect(QPoint(left, middle - 3), QPoint(right, middle + 3)), band);
        }

        QColor tick = palette().color(QPalette::ButtonText);
        tick.setAlpha(170);
        painter.setPen(tick);
        for (const int mark : m_marks) {
            if (mark <= minimum() || mark >= maximum())
                continue;
            const int x = positionOf(mark);
            painter.drawLine(x, middle - 5, x, middle + 5);
        }

        painter.setPen(QPen(loopColor(), 2));
        for (const int point : {m_loopA, m_loopB}) {
            if (point >= 0) {
                const int x = positionOf(point);
                painter.drawLine(x, middle - 7, x, middle + 7);
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || maximum() <= minimum()) {
            QSlider::mousePressEvent(event);
            return;
        }

        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderHandle, this);
        if (handle.contains(event->position().toPoint())) {
            QSlider::mousePressEvent(event);
            return;
        }

        const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderGroove, this);
        const int span = groove.width() - handle.width();
        if (span <= 0) {
            QSlider::mousePressEvent(event);
            return;
        }

        const int x = event->position().toPoint().x() - groove.x() - handle.width() / 2;
        const int value = QStyle::sliderValueFromPosition(minimum(), maximum(), x, span,
                                                          option.upsideDown);
        setValue(value);
        emit sliderMoved(value);
        emit sliderReleased();
        event->accept();
    }

private:
    // Amber reads against both light and dark themes and differs from the blue
    // that most styles use for the played part of the bar.
    static QColor loopColor() { return QColor(235, 150, 0); }

    QVector<int> m_marks;
    int m_loopA = -1;
    int m_loopB = -1;
};
