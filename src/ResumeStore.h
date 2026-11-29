#pragma once

#include <QHash>
#include <QSet>
#include <QString>

// Remembers where playback stopped in each file, so opening the file again carries
// on from there. The records live in one JSON file in the user's data folder,
// ~/.local/share/spool/resume.json.
//
// A file is tracked when it is at least kMinDuration long, so songs and short clips
// always start at the beginning. A position counts when it is at least kMinPosition
// in, and not within the end of the file. The end is the last kEndFraction of the
// duration, or kEndMargin seconds when that is longer, which is where credits and
// the last moments of a recording are. A file that plays to its end is forgotten.
class ResumeStore
{
public:
    static constexpr double kMinDuration = 300.0;
    static constexpr double kMinPosition = 30.0;
    static constexpr double kEndMargin = 30.0;
    static constexpr double kEndFraction = 0.05;
    static constexpr int kMaxEntries = 1000;
    // A file whose length differs from the record by more than this is another file.
    static constexpr double kDurationTolerance = 2.0;

    struct Record
    {
        double position = 0.0;
        double duration = 0.0;
        qint64 size = 0; // bytes, 0 for a URL
        qint64 saved = 0; // seconds since the epoch, the oldest records go first
    };

    explicit ResumeStore(const QString &path = defaultPath());

    static QString defaultPath();

    static bool isTracked(double duration);
    static bool worthKeeping(double position, double duration);

    // The name a media location has in the store, and in *size the number of bytes
    // that go with it. Empty for what Spool does not track: a file that is missing,
    // and any address that is not HTTP or HTTPS.
    static QString keyFor(const QString &location, qint64 *size);

    // Where to carry on playing a file of this size and duration (0 when the duration
    // is not known yet), or a negative number to start at the beginning. A record that
    // fits a different file is dropped on the way.
    double resumePosition(const QString &key, qint64 size, double duration);

    // Records a position, or forgets the file when the position is not worth keeping.
    void remember(const QString &key, qint64 size, double position, double duration);
    void forget(const QString &key);
    void clear();

    int count() const { return static_cast<int>(m_records.size()); }
    bool contains(const QString &key) const { return m_records.contains(key); }
    bool hasChanges() const { return m_cleared || !m_changed.isEmpty(); }
    QString path() const { return m_path; }

    // Writes what changed since the last call. The file is read again first and only
    // the records this copy changed are applied to it, so a second copy of Spool that
    // wrote in the meantime keeps its records. Returns false when the file cannot be written.
    bool flush();

private:
    bool readFile(QHash<QString, Record> *records) const;

    QString m_path;
    QHash<QString, Record> m_records;
    QSet<QString> m_changed; // keys that were set or removed since the last flush
    bool m_cleared = false;
};
