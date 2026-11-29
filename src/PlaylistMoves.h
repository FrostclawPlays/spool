#pragma once

#include <QList>
#include <QVector>

#include <algorithm>
#include <numeric>

// Works out the mpv commands that move entries of the playlist, so a drag, the
// keyboard, and the context menu share one piece of logic.
namespace PlaylistMoves {

// One "playlist-move from to" command. The entry at index `from` goes in front of
// the entry that is at index `to` when the command runs. `to` equal to the number
// of entries means the end of the list.
struct Move
{
    int from = 0;
    int to = 0;
};

struct Plan
{
    QVector<Move> moves;
    int firstRow = 0; // where the moved entries start once the moves are done
    int rowCount = 0; // how many entries moved
};

// Moves the entries at `rows` into the gap `slot`. Rows and slot count in the list as
// it is before the move: slot 0 is above the first entry, and slot `count` is below
// the last. The moved entries keep their order and end up next to each other. Rows
// that are repeated or out of range are ignored. Nothing to do gives no moves.
inline Plan plan(int count, QList<int> rows, int slot)
{
    Plan result;
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    rows.erase(std::remove_if(rows.begin(), rows.end(), [count](int row) { return row < 0 || row >= count; }),
               rows.end());
    if (rows.isEmpty())
        return result;
    slot = std::clamp(slot, 0, count);

    const auto selected = [&rows](int id) { return std::binary_search(rows.begin(), rows.end(), id); };

    // Where the block starts is the number of entries above the slot that stay out of it.
    int above = 0;
    for (int i = 0; i < slot; ++i) {
        if (!selected(i))
            ++above;
    }
    result.firstRow = above;
    result.rowCount = static_cast<int>(rows.size());

    // The order that has to come out, as entry numbers from before the move.
    QVector<int> order(count);
    std::iota(order.begin(), order.end(), 0);
    QVector<int> target;
    target.reserve(count);
    for (int i = 0; i < count; ++i) {
        if (!selected(i))
            target.append(i);
    }
    for (int i = 0; i < rows.size(); ++i)
        target.insert(above + i, rows.at(i));
    if (target == order)
        return result;

    // Each entry in turn goes in front of the first entry below the slot that is not
    // moving, which stacks them up in their own order. A run of them takes one move each.
    int anchor = -1;
    for (int i = slot; i < count; ++i) {
        if (!selected(i)) {
            anchor = i;
            break;
        }
    }
    for (const int id : rows) {
        const int from = static_cast<int>(order.indexOf(id));
        const int to = anchor < 0 ? static_cast<int>(order.size()) : static_cast<int>(order.indexOf(anchor));
        if (to == from || to == from + 1)
            continue; // already there
        result.moves.append(Move{from, to});
        order.removeAt(from);
        order.insert(to > from ? to - 1 : to, id);
    }
    return result;
}

} // namespace PlaylistMoves
