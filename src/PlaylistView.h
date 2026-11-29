#pragma once

#include <QList>
#include <QListWidget>
#include <QStringList>

class QTimer;

// The playlist panel. It does not move or remove anything itself. A drag inside it
// reports which rows go to which gap, and a drop of files from a file manager reports
// the files and the gap, and the window carries both out through mpv, which owns the
// playlist. The list then shows what mpv has.
class PlaylistView : public QListWidget
{
    Q_OBJECT

public:
    explicit PlaylistView(QWidget *parent = nullptr);

    // The selected rows in ascending order.
    QList<int> selectedRows() const;

    // Selects exactly these rows and makes the first one current, without scrolling
    // the list to it when it is already in view.
    void selectRows(int first, int count);

signals:
    // `slot` counts gaps in the list as it is: 0 above the first row, count() below the last.
    void rowsMoved(const QList<int> &rows, int slot);
    void targetsDropped(const QStringList &targets, int slot);

protected:
    void startDrag(Qt::DropActions supportedActions) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    enum class Source { None, Rows, Files };

    Source sourceOf(const QDropEvent *event) const;
    int slotAt(const QPoint &viewportPosition) const;
    void setDropSlot(int slot);
    void scrollNearEdge();
    QPixmap dragPixmap(const QList<int> &rows) const;

    int m_dropSlot = -1;
    QPoint m_dragPosition;
    QTimer *m_scrollTimer = nullptr;
};
