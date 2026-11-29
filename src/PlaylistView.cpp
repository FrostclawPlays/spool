#include "PlaylistView.h"

#include <QApplication>
#include <QDataStream>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontMetrics>
#include <QItemSelectionModel>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>

#include <algorithm>

namespace {

const char kRowsMime[] = "application/x-spool-playlist-rows";

// Dragging within this many pixels of the top or bottom edge scrolls the list.
constexpr int kScrollZone = 28;

QStringList targetsOf(const QMimeData *mime)
{
    QStringList targets;
    for (const QUrl &url : mime->urls())
        targets << (url.isLocalFile() ? url.toLocalFile() : url.toString());
    return targets;
}

} // namespace

PlaylistView::PlaylistView(QWidget *parent)
    : QListWidget(parent)
{
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragEnabled(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDropIndicatorShown(false); // the line is drawn in paintEvent()
    setDefaultDropAction(Qt::MoveAction);

    m_scrollTimer = new QTimer(this);
    m_scrollTimer->setInterval(40);
    connect(m_scrollTimer, &QTimer::timeout, this, &PlaylistView::scrollNearEdge);
}

QList<int> PlaylistView::selectedRows() const
{
    QList<int> rows;
    const auto items = selectedItems();
    rows.reserve(items.size());
    for (const QListWidgetItem *item : items)
        rows.append(row(item));
    std::sort(rows.begin(), rows.end());
    return rows;
}

void PlaylistView::selectRows(int first, int count)
{
    if (first < 0 || first >= this->count() || count <= 0)
        return;
    clearSelection();
    const int last = std::min(first + count, this->count());
    for (int i = first; i < last; ++i)
        item(i)->setSelected(true);
    selectionModel()->setCurrentIndex(model()->index(first, 0), QItemSelectionModel::NoUpdate);
}

PlaylistView::Source PlaylistView::sourceOf(const QDropEvent *event) const
{
    const QMimeData *mime = event->mimeData();
    if (event->source() == this && mime->hasFormat(QString::fromLatin1(kRowsMime)))
        return Source::Rows;
    if (mime->hasUrls())
        return Source::Files;
    return Source::None;
}

int PlaylistView::slotAt(const QPoint &position) const
{
    if (count() == 0)
        return 0;
    const QModelIndex index = indexAt(position);
    if (index.isValid()) {
        const QRect rect = visualRect(index);
        return index.row() + (position.y() >= rect.center().y() ? 1 : 0);
    }
    // Between rows is not possible in a list, so this is above the first or below the last.
    return position.y() < visualRect(model()->index(0, 0)).top() ? 0 : count();
}

void PlaylistView::setDropSlot(int slot)
{
    if (slot == m_dropSlot)
        return;
    m_dropSlot = slot;
    viewport()->update();
}

QPixmap PlaylistView::dragPixmap(const QList<int> &rows) const
{
    QString text = item(rows.first())->text();
    if (rows.size() > 1)
        text += QObject::tr("  (+%1 more)").arg(rows.size() - 1);

    const qreal ratio = devicePixelRatioF();
    const QFontMetrics metrics(font());
    const int width = std::min(metrics.horizontalAdvance(text) + 32, 360); // 12 px of padding each side and some slack
    const int height = metrics.height() + 12;
    QPixmap pixmap(QSize(width, height) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    QColor background = palette().color(QPalette::Highlight);
    background.setAlpha(220);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(background);
    painter.drawRoundedRect(QRectF(0, 0, width, height), 4, 4);
    painter.setPen(palette().color(QPalette::HighlightedText));
    painter.drawText(QRect(12, 0, width - 24, height), Qt::AlignVCenter | Qt::AlignLeft,
                     metrics.elidedText(text, Qt::ElideRight, width - 24));
    return pixmap;
}

void PlaylistView::startDrag(Qt::DropActions)
{
    const QList<int> rows = selectedRows();
    if (rows.isEmpty())
        return;

    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    stream << rows;
    auto *mime = new QMimeData;
    mime->setData(QString::fromLatin1(kRowsMime), payload);

    auto *drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->setPixmap(dragPixmap(rows));
    drag->setHotSpot(QPoint(12, 10));
    // The rows stay where they are until mpv has moved them, so whatever the outcome
    // of the drag, nothing is taken out of the list here.
    drag->exec(Qt::MoveAction, Qt::MoveAction);

    m_scrollTimer->stop();
    setDropSlot(-1);
}

void PlaylistView::dragEnterEvent(QDragEnterEvent *event)
{
    if (sourceOf(event) == Source::None) {
        event->ignore();
        return;
    }
    event->setDropAction(sourceOf(event) == Source::Rows ? Qt::MoveAction : Qt::CopyAction);
    event->accept();
    m_dragPosition = event->position().toPoint();
    setDropSlot(slotAt(m_dragPosition));
    m_scrollTimer->start();
}

void PlaylistView::dragMoveEvent(QDragMoveEvent *event)
{
    const Source source = sourceOf(event);
    if (source == Source::None) {
        event->ignore();
        return;
    }
    // Files are copied in. Accepting a "move" of files would let a file manager
    // treat them as moved away.
    event->setDropAction(source == Source::Rows ? Qt::MoveAction : Qt::CopyAction);
    event->accept();
    m_dragPosition = event->position().toPoint();
    setDropSlot(slotAt(m_dragPosition));
}

void PlaylistView::dragLeaveEvent(QDragLeaveEvent *event)
{
    m_scrollTimer->stop();
    setDropSlot(-1);
    event->accept();
}

void PlaylistView::dropEvent(QDropEvent *event)
{
    const Source source = sourceOf(event);
    const int slot = slotAt(event->position().toPoint());
    m_scrollTimer->stop();
    setDropSlot(-1);

    if (source == Source::Rows) {
        QByteArray payload = event->mimeData()->data(QString::fromLatin1(kRowsMime));
        QDataStream stream(&payload, QIODevice::ReadOnly);
        QList<int> rows;
        stream >> rows;
        event->setDropAction(Qt::MoveAction);
        event->accept();
        // After the drag has finished, because the window rebuilds the list.
        QTimer::singleShot(0, this, [this, rows, slot] { emit rowsMoved(rows, slot); });
    } else if (source == Source::Files) {
        const QStringList targets = targetsOf(event->mimeData());
        event->setDropAction(Qt::CopyAction);
        event->accept();
        if (!targets.isEmpty())
            QTimer::singleShot(0, this, [this, targets, slot] { emit targetsDropped(targets, slot); });
    } else {
        event->ignore();
    }
}

void PlaylistView::scrollNearEdge()
{
    QScrollBar *bar = verticalScrollBar();
    if (!bar || bar->maximum() == 0)
        return;
    const int y = m_dragPosition.y();
    int step = 0;
    if (y < kScrollZone)
        step = -bar->singleStep();
    else if (y > viewport()->height() - kScrollZone)
        step = bar->singleStep();
    if (step == 0)
        return;
    bar->setValue(bar->value() + step);
    setDropSlot(slotAt(m_dragPosition));
}

void PlaylistView::paintEvent(QPaintEvent *event)
{
    QListWidget::paintEvent(event);
    if (m_dropSlot < 0)
        return;

    int y = 0;
    if (count() > 0) {
        y = m_dropSlot < count() ? visualRect(model()->index(m_dropSlot, 0)).top()
                                 : visualRect(model()->index(count() - 1, 0)).bottom() + 1;
    }
    y = std::clamp(y, 1, std::max(1, viewport()->height() - 2));
    QPainter painter(viewport());
    painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
    painter.drawLine(0, y, viewport()->width(), y);
}
