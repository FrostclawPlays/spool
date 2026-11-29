#include "CoverArt.h"

#include <QBuffer>
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>

extern "C" {
#include <libavcodec/codec_id.h>
#include <libavformat/avformat.h>
}

namespace {

// The cache is cleaned up when it grows past the first number, down to the second.
constexpr int kCacheHighWater = 200;
constexpr int kCacheLowWater = 100;

QString cacheDirectory()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QString() : base + QStringLiteral("/mpris-art");
}

void trimCache(const QDir &directory)
{
    QFileInfoList files = directory.entryInfoList(QDir::Files, QDir::Time | QDir::Reversed); // oldest first
    int excess = static_cast<int>(files.size()) - kCacheLowWater;
    if (files.size() <= kCacheHighWater)
        return;
    for (const QFileInfo &file : files) {
        if (excess-- <= 0)
            break;
        QFile::remove(file.absoluteFilePath());
    }
}

// The picture attached to the file, as the bytes of an image file. The file
// extension to use for it goes to *extension.
QByteArray embeddedPicture(const QString &mediaFile, QString *extension)
{
    AVFormatContext *context = nullptr;
    if (avformat_open_input(&context, mediaFile.toUtf8().constData(), nullptr, nullptr) < 0)
        return {};

    QByteArray picture;
    AVCodecID codec = AV_CODEC_ID_NONE;
    for (unsigned int index = 0; index < context->nb_streams; ++index) {
        const AVStream *stream = context->streams[index];
        if (!(stream->disposition & AV_DISPOSITION_ATTACHED_PIC) || stream->attached_pic.size <= 0)
            continue;
        picture = QByteArray(reinterpret_cast<const char *>(stream->attached_pic.data), stream->attached_pic.size);
        codec = stream->codecpar->codec_id;
        break;
    }
    avformat_close_input(&context);

    if (picture.isEmpty())
        return {};
    if (codec == AV_CODEC_ID_MJPEG) {
        *extension = QStringLiteral("jpg");
    } else if (codec == AV_CODEC_ID_PNG) {
        *extension = QStringLiteral("png");
    } else {
        // Shells read jpg and png reliably and the rest unevenly, so convert.
        const QImage image = QImage::fromData(picture);
        if (image.isNull())
            return {};
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG"))
            return {};
        picture = png;
        *extension = QStringLiteral("png");
    }
    return picture;
}

QString embeddedCoverFile(const QFileInfo &media)
{
    const QString directory = cacheDirectory();
    if (directory.isEmpty())
        return {};

    // One cache entry per file as it is now, so an edited cover replaces the old one.
    // All three in one arg() call, so a "%2" in the path is not replaced.
    const QByteArray key = QStringLiteral("%1|%2|%3")
                               .arg(media.absoluteFilePath(), QString::number(media.size()),
                                    QString::number(media.lastModified().toMSecsSinceEpoch()))
                               .toUtf8();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex());
    for (const QString &extension : {QStringLiteral("jpg"), QStringLiteral("png")}) {
        const QString cached = directory + QLatin1Char('/') + name + QLatin1Char('.') + extension;
        if (QFileInfo::exists(cached))
            return cached;
    }

    QString extension;
    const QByteArray picture = embeddedPicture(media.absoluteFilePath(), &extension);
    if (picture.isEmpty() || !QDir().mkpath(directory))
        return {};

    QString target = directory + QLatin1Char('/') + name + QLatin1Char('.') + extension;
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(picture) != picture.size() || !file.commit())
        return {};
    trimCache(QDir(directory));
    return target;
}

// An image in the same folder: first one named like the media file, then the
// usual cover names in the order they are listed here.
QString sidecarCover(const QFileInfo &media)
{
    static const QStringList stems = {QStringLiteral("cover"),    QStringLiteral("folder"),
                                      QStringLiteral("front"),    QStringLiteral("albumart"),
                                      QStringLiteral("album"),    QStringLiteral("poster"),
                                      QStringLiteral("thumb")};
    static const QStringList extensions = {QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                           QStringLiteral("png"), QStringLiteral("webp")};

    const QString ownStem = media.completeBaseName().toLower();
    QString best;
    int bestRank = -1;
    const QFileInfoList files = media.absoluteDir().entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo &file : files) {
        if (!extensions.contains(file.suffix().toLower()))
            continue;
        const QString stem = file.completeBaseName().toLower();
        int rank = -1; // higher wins
        if (stem == ownStem)
            rank = static_cast<int>(stems.size()) + 1;
        else if (const int position = static_cast<int>(stems.indexOf(stem)); position >= 0)
            rank = static_cast<int>(stems.size()) - position;
        if (rank > bestRank) {
            bestRank = rank;
            best = file.absoluteFilePath();
        }
    }
    return best;
}

} // namespace

namespace CoverArt {

QString find(const QString &mediaFile)
{
    const QFileInfo media(mediaFile);
    if (!media.isFile())
        return {};
    const QString embedded = embeddedCoverFile(media);
    return embedded.isEmpty() ? sidecarCover(media) : embedded;
}

} // namespace CoverArt
