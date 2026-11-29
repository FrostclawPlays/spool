#include "PlaylistFile.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace PlaylistFile {

QString savedDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
           + QStringLiteral("/spool/playlists");
}

QStringList savedPlaylists()
{
    const QDir dir(savedDirectory());
    QStringList names =
        dir.entryList({QStringLiteral("*.m3u8"), QStringLiteral("*.m3u")}, QDir::Files | QDir::Readable);
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(names.begin(), names.end(),
              [&collator](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
    QStringList paths;
    for (const QString &name : names)
        paths << dir.filePath(name);
    return paths;
}

QByteArray serialize(const QList<Entry> &entries, const QString &directory, int *skipped)
{
    int left = 0;
    const QDir base(QDir::cleanPath(QFileInfo(directory).absoluteFilePath()));
    QString text = QStringLiteral("#EXTM3U\n");

    for (const Entry &entry : entries) {
        const QString &location = entry.location;
        if (location.isEmpty() || location.contains(QLatin1Char('\n')) || location.contains(QLatin1Char('\r'))
            || location != location.trimmed()) {
            ++left;
            continue;
        }

        QString line;
        if (location.contains(QStringLiteral("://"))) {
            line = location;
        } else {
            const QString absolute = QDir::cleanPath(QFileInfo(location).absoluteFilePath());
            const QString relative = base.relativeFilePath(absolute);
            const bool below = !QDir::isAbsolutePath(relative) && relative != QLatin1String("..")
                               && !relative.startsWith(QStringLiteral("../"));
            line = below ? relative : absolute;
            // A line that starts with "#" is a comment to a reader.
            if (line.startsWith(QLatin1Char('#')))
                line.prepend(QStringLiteral("./"));
        }

        QString title = entry.title;
        title.replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('\r'), QLatin1Char(' '));
        title = title.trimmed();
        if (!title.isEmpty())
            text += QStringLiteral("#EXTINF:-1,") + title + QLatin1Char('\n');
        text += line + QLatin1Char('\n');
    }

    if (skipped)
        *skipped = left;
    return text.toUtf8();
}

bool save(const QString &path, const QList<Entry> &entries, QString *error, int *skipped)
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };

    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath()))
        return fail(QObject::tr("The folder %1 cannot be created.").arg(QDir::toNativeSeparators(info.absolutePath())));

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    const QByteArray data = serialize(entries, info.absolutePath(), skipped);
    if (file.write(data) != data.size())
        return fail(file.errorString());
    if (!file.commit())
        return fail(file.errorString());
    return true;
}

} // namespace PlaylistFile
