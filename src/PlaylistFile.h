#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// Saved playlists are M3U8 files: plain UTF-8 text with one file or URL per line,
// which mpv, VLC, and most other players read. Spool writes them, and mpv reads
// them back, so a saved playlist also opens in any other player.
namespace PlaylistFile {

struct Entry
{
    QString location; // a file path or a URL, as mpv has it
    QString title;    // optional, only kept when the playlist gave one
};

// The folder that holds the playlists the File menu lists:
// ~/.local/share/spool/playlists, or the same place under XDG_DATA_HOME.
QString savedDirectory();

// The playlists in savedDirectory(), as full paths in name order.
QStringList savedPlaylists();

// The text of the playlist file. Paths below `directory`, the folder the playlist
// goes in, are written relative to it, so a folder that holds both the playlist and
// the media can move as a whole. Other paths are written in full. Entries that
// cannot stand on a line of their own (a newline in the name, or spaces at either
// end that a reader would trim) are left out and counted in *skipped.
QByteArray serialize(const QList<Entry> &entries, const QString &directory, int *skipped = nullptr);

// Writes the file in one step, so a failure leaves an older copy as it was. Creates
// the folder when needed. Returns false and describes the reason in *error on failure.
bool save(const QString &path, const QList<Entry> &entries, QString *error, int *skipped = nullptr);

} // namespace PlaylistFile
