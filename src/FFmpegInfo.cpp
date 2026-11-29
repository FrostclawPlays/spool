#include "FFmpegInfo.h"

#include <QMultiHash>
#include <QSet>

#include <algorithm>
#include <iterator>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace {

struct CodecCheck {
    const char *label;
    AVCodecID id;
};

struct ContainerCheck {
    const char *label;
    const char *demuxer;
};

const CodecCheck kVideoCodecs[] = {
    {"AV1", AV_CODEC_ID_AV1},
    {"VP9", AV_CODEC_ID_VP9},
    {"VP8", AV_CODEC_ID_VP8},
    {"Theora", AV_CODEC_ID_THEORA},
    {"Dirac", AV_CODEC_ID_DIRAC},
    {"FFV1", AV_CODEC_ID_FFV1},
    {"Ut Video", AV_CODEC_ID_UTVIDEO},
    {"HuffYUV", AV_CODEC_ID_HUFFYUV},
    {"Motion JPEG", AV_CODEC_ID_MJPEG},
};

const CodecCheck kAudioCodecs[] = {
    {"Opus", AV_CODEC_ID_OPUS},
    {"Vorbis", AV_CODEC_ID_VORBIS},
    {"FLAC", AV_CODEC_ID_FLAC},
    {"Speex", AV_CODEC_ID_SPEEX},
    {"WavPack", AV_CODEC_ID_WAVPACK},
    {"TTA (True Audio)", AV_CODEC_ID_TTA},
    {"Monkey's Audio (APE)", AV_CODEC_ID_APE},
    {"ALAC", AV_CODEC_ID_ALAC},
    {"MP3", AV_CODEC_ID_MP3},
    {"PCM 16-bit little endian", AV_CODEC_ID_PCM_S16LE},
};

const ContainerCheck kContainers[] = {
    {"Matroska and WebM", "matroska"},
    {"Ogg", "ogg"},
    {"WAV", "wav"},
    {"FLAC", "flac"},
    {"MP3", "mp3"},
    {"AIFF", "aiff"},
    {"Monkey's Audio", "ape"},
    {"WavPack", "wv"},
    {"True Audio", "tta"},
    {"AVI", "avi"},
    {"MP4 and QuickTime", "mov"},
    {"MPEG transport stream", "mpegts"},
    {"MPEG program stream", "mpeg"},
    {"Flash Video", "flv"},
    {"IVF", "ivf"},
    {"NUT", "nut"},
    {"YUV4MPEG", "yuv4mpegpipe"},
    {"Core Audio Format", "caf"},
};

QString fromC(const char *text)
{
    return text ? QString::fromUtf8(text) : QString();
}

QString mediaTypeName(AVMediaType type)
{
    switch (type) {
    case AVMEDIA_TYPE_VIDEO: return QStringLiteral("Video");
    case AVMEDIA_TYPE_AUDIO: return QStringLiteral("Audio");
    case AVMEDIA_TYPE_SUBTITLE: return QStringLiteral("Subtitle");
    case AVMEDIA_TYPE_DATA: return QStringLiteral("Data");
    case AVMEDIA_TYPE_ATTACHMENT: return QStringLiteral("Attachment");
    default: break;
    }
    return QStringLiteral("Other");
}

QString versionString(unsigned version)
{
    return QStringLiteral("%1.%2.%3")
        .arg(AV_VERSION_MAJOR(version))
        .arg(AV_VERSION_MINOR(version))
        .arg(AV_VERSION_MICRO(version));
}

} // namespace

namespace FFmpegInfo {

QVector<DecoderRow> decoders()
{
    QVector<DecoderRow> rows;
    void *iterator = nullptr;
    while (const AVCodec *codec = av_codec_iterate(&iterator)) {
        if (!av_codec_is_decoder(codec))
            continue;
        rows.push_back({fromC(codec->name), mediaTypeName(codec->type),
                        fromC(avcodec_get_name(codec->id)), fromC(codec->long_name)});
    }
    std::sort(rows.begin(), rows.end(),
              [](const DecoderRow &a, const DecoderRow &b) { return a.name < b.name; });
    return rows;
}

QVector<DemuxerRow> demuxers()
{
    QVector<DemuxerRow> rows;
    void *iterator = nullptr;
    while (const AVInputFormat *format = av_demuxer_iterate(&iterator)) {
        rows.push_back({fromC(format->name), fromC(format->long_name), fromC(format->extensions)});
    }
    std::sort(rows.begin(), rows.end(),
              [](const DemuxerRow &a, const DemuxerRow &b) { return a.name < b.name; });
    return rows;
}

QStringList protocols()
{
    QStringList names;
    void *iterator = nullptr;
    while (const char *name = avio_enum_protocols(&iterator, 0))
        names << fromC(name);
    names.sort();
    return names;
}

QVector<OpenFormatCheck> openFormatChecks()
{
    QMultiHash<int, QString> decodersById;
    void *iterator = nullptr;
    while (const AVCodec *codec = av_codec_iterate(&iterator)) {
        if (av_codec_is_decoder(codec))
            decodersById.insert(static_cast<int>(codec->id), fromC(codec->name));
    }

    QVector<OpenFormatCheck> checks;

    const auto addCodecs = [&](const QString &family, const CodecCheck *first, const CodecCheck *last) {
        for (const CodecCheck *check = first; check != last; ++check) {
            QStringList names = decodersById.values(static_cast<int>(check->id));
            names.sort();
            checks.push_back({family, QString::fromLatin1(check->label), !names.isEmpty(),
                              names.join(QStringLiteral(", "))});
        }
    };
    addCodecs(QStringLiteral("Video codec"), std::begin(kVideoCodecs), std::end(kVideoCodecs));
    addCodecs(QStringLiteral("Audio codec"), std::begin(kAudioCodecs), std::end(kAudioCodecs));

    for (const ContainerCheck &check : kContainers) {
        const AVInputFormat *format = av_find_input_format(check.demuxer);
        checks.push_back({QStringLiteral("Container"), QString::fromLatin1(check.label),
                          format != nullptr, format ? fromC(format->name) : QString()});
    }

    return checks;
}

QStringList mediaExtensions()
{
    // Demuxers exist for images, subtitles, and text art as well. Leave those
    // out of the "Media files" filter; the "All files" filter still lists them.
    static const QStringList excludedList = {
        "txt", "srt", "ass", "ssa", "sub", "vtt", "smi", "bin", "xbin", "adf", "idf", "ans",
        "asc", "diz", "nfo", "tty", "jpg", "jpeg", "jfif", "png", "apng", "bmp", "tif", "tiff",
        "pgm", "ppm", "pbm", "pam", "pnm", "pgmyuv", "tga", "sgi", "xbm", "xpm", "xwd", "dds",
        "dpx", "exr", "jp2", "j2k", "pcx", "sun", "ras", "rs", "im1", "im8", "im24", "sunras",
        "jls", "qoi", "svg", "pix", "hdr", "pic", "psd", "jxl", "webp", "avif", "heic", "pfm",
        "vbn", "ptx", "xface", "xl", "pgx", "y", "ljpg", "mjpg_stills", "gif", "cdg", "lrc",
        "mpl2", "pjs", "sbv", "stl", "sup", "jss", "ttml", "scc", "mks_sub",
    };
    static const QSet<QString> excluded(excludedList.begin(), excludedList.end());

    QSet<QString> extensions;
    void *iterator = nullptr;
    while (const AVInputFormat *format = av_demuxer_iterate(&iterator)) {
        if (!format->extensions)
            continue;
        const QStringList parts = fromC(format->extensions).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &part : parts) {
            const QString extension = part.trimmed().toLower();
            if (!extension.isEmpty() && !excluded.contains(extension))
                extensions.insert(extension);
        }
    }

    QStringList sorted(extensions.begin(), extensions.end());
    sorted.sort();
    return sorted;
}

QString versionSummary()
{
    return QStringLiteral("FFmpeg %1 (libavcodec %2, libavformat %3, libavutil %4)")
        .arg(fromC(av_version_info()), versionString(avcodec_version()),
             versionString(avformat_version()), versionString(avutil_version()));
}

QString license()
{
    return fromC(avcodec_license());
}

QString configuration()
{
    return fromC(avcodec_configuration());
}

} // namespace FFmpegInfo
