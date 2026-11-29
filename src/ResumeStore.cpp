#include "ResumeStore.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

// The part of the file's end that does not count as a place to resume.
double endMargin(double duration)
{
    return std::max(ResumeStore::kEndMargin, duration * ResumeStore::kEndFraction);
}

} // namespace

ResumeStore::ResumeStore(const QString &path)
    : m_path(path)
{
    QHash<QString, Record> records;
    if (readFile(&records))
        m_records = records;
}

QString ResumeStore::defaultPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
           + QStringLiteral("/spool/resume.json");
}

bool ResumeStore::isTracked(double duration)
{
    return duration >= kMinDuration;
}

bool ResumeStore::worthKeeping(double position, double duration)
{
    if (!isTracked(duration) || !(position >= kMinPosition))
        return false;
    return position < duration - endMargin(duration);
}

QString ResumeStore::keyFor(const QString &location, qint64 *size)
{
    if (size)
        *size = 0;
    if (location.isEmpty())
        return {};
    if (location.contains(QStringLiteral("://"))) {
        const QString scheme = QUrl(location).scheme().toLower();
        return scheme == QLatin1String("http") || scheme == QLatin1String("https") ? location : QString();
    }
    const QFileInfo info(location);
    QString canonical = info.canonicalFilePath(); // empty when the file is missing
    if (canonical.isEmpty() || !info.isFile())
        return {};
    if (size)
        *size = info.size();
    return canonical;
}

double ResumeStore::resumePosition(const QString &key, qint64 size, double duration)
{
    const auto found = m_records.constFind(key);
    if (found == m_records.constEnd())
        return -1.0;
    const Record &record = found.value();

    // The same name with another size or length is another file, and its position
    // means nothing here.
    const bool otherFile = record.size != size
                           || (duration > 0.0 && std::fabs(duration - record.duration) > kDurationTolerance);
    if (otherFile) {
        forget(key);
        return -1.0;
    }
    const double length = duration > 0.0 ? duration : record.duration;
    if (!worthKeeping(record.position, length)) {
        forget(key);
        return -1.0;
    }
    return record.position;
}

void ResumeStore::remember(const QString &key, qint64 size, double position, double duration)
{
    if (key.isEmpty())
        return;
    if (!worthKeeping(position, duration)) {
        forget(key);
        return;
    }
    // The periodic save of a file that has hardly moved, or none at all while it is
    // paused, is not worth a write.
    const auto known = m_records.constFind(key);
    if (known != m_records.constEnd() && known->size == size && known->duration == duration
        && std::fabs(known->position - position) < 1.0)
        return;

    Record record;
    record.position = position;
    record.duration = duration;
    record.size = size;
    record.saved = QDateTime::currentSecsSinceEpoch();
    m_records.insert(key, record);
    m_changed.insert(key);
}

void ResumeStore::forget(const QString &key)
{
    if (m_records.remove(key) > 0)
        m_changed.insert(key);
}

void ResumeStore::clear()
{
    if (m_records.isEmpty() && !m_cleared)
        return;
    m_records.clear();
    m_changed.clear();
    m_cleared = true;
}

bool ResumeStore::readFile(QHash<QString, Record> *records) const
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        std::fprintf(stderr, "Spool: %s cannot be read, so saved positions start again.\n",
                     m_path.toLocal8Bit().constData());
        return false;
    }
    const QJsonObject files = document.object().value(QStringLiteral("files")).toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QJsonObject entry = it.value().toObject();
        Record record;
        record.position = entry.value(QStringLiteral("position")).toDouble(-1.0);
        record.duration = entry.value(QStringLiteral("duration")).toDouble(0.0);
        record.size = static_cast<qint64>(entry.value(QStringLiteral("size")).toDouble(0.0));
        record.saved = static_cast<qint64>(entry.value(QStringLiteral("saved")).toDouble(0.0));
        if (record.position >= 0.0 && record.duration > 0.0)
            records->insert(it.key(), record);
    }
    return true;
}

bool ResumeStore::flush()
{
    if (!hasChanges())
        return true;
    if (!QDir().mkpath(QFileInfo(m_path).absolutePath()))
        return false;

    // A short wait is enough: the other holder only reads and writes a small file.
    QLockFile lock(m_path + QStringLiteral(".lock"));
    lock.setStaleLockTime(5000);
    lock.tryLock(2000);

    QHash<QString, Record> merged;
    readFile(&merged);
    if (m_cleared)
        merged.clear();
    for (const QString &key : std::as_const(m_changed)) {
        const auto mine = m_records.constFind(key);
        if (mine != m_records.constEnd())
            merged.insert(key, mine.value());
        else
            merged.remove(key);
    }

    // Past the limit the records that were saved longest ago go first.
    if (merged.size() > kMaxEntries) {
        QList<QPair<qint64, QString>> byAge;
        byAge.reserve(merged.size());
        for (auto it = merged.constBegin(); it != merged.constEnd(); ++it)
            byAge.append(QPair<qint64, QString>{it.value().saved, it.key()});
        std::sort(byAge.begin(), byAge.end());
        for (int i = 0; i < byAge.size() - kMaxEntries; ++i)
            merged.remove(byAge.at(i).second);
    }

    QJsonObject files;
    for (auto it = merged.constBegin(); it != merged.constEnd(); ++it) {
        QJsonObject entry;
        entry.insert(QStringLiteral("position"), it.value().position);
        entry.insert(QStringLiteral("duration"), it.value().duration);
        entry.insert(QStringLiteral("size"), static_cast<double>(it.value().size));
        entry.insert(QStringLiteral("saved"), static_cast<double>(it.value().saved));
        files.insert(it.key(), entry);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("files"), files);

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    // The paths in it show what the user watched, so only the user can read them.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (!file.commit())
        return false;

    m_records = merged;
    m_changed.clear();
    m_cleared = false;
    return true;
}
