#include "HwProbeShared.h"

#include <QLibrary>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
}

namespace HwProbe {
namespace detail {

Row makeRow(const QString &technology, const QString &check, State state, const QString &detail)
{
    Row row;
    row.technology = technology;
    row.check = check;
    row.state = state;
    row.detail = detail;
    return row;
}

State fromBool(bool ok)
{
    return ok ? State::Ok : State::Missing;
}

// Returns whether libmpv accepts hwdec=<value>, or Info when mpv was not asked.
Row mpvRow(const QString &technology, const QMap<QString, bool> &mpv, const QString &value, bool *accepted)
{
    if (mpv.isEmpty()) {
        *accepted = true;
        return makeRow(technology, QStringLiteral("libmpv accepts hwdec=%1").arg(value), State::Info,
                       QStringLiteral("not checked"));
    }
    *accepted = mpv.value(value, false);
    return makeRow(technology, QStringLiteral("libmpv accepts hwdec=%1").arg(value), fromBool(*accepted),
                   *accepted ? QString() : QStringLiteral("this libmpv was built without the %1 hwdec").arg(value));
}

void addVerdict(Report &report, const QString &technology, State state, const QString &summary)
{
    Verdict verdict;
    verdict.technology = technology;
    verdict.state = state;
    verdict.summary = summary;
    report.verdicts.push_back(verdict);
}

bool libraryLoads(const QString &name, int version)
{
    QLibrary library(name);
    if (version >= 0)
        library.setFileNameAndVersion(name, version);
    const bool ok = library.load();
    if (ok)
        library.unload();
    return ok;
}

bool ffmpegHasDeviceType(AVHWDeviceType type)
{
    AVHWDeviceType current = AV_HWDEVICE_TYPE_NONE;
    while ((current = av_hwdevice_iterate_types(current)) != AV_HWDEVICE_TYPE_NONE) {
        if (current == type)
            return true;
    }
    return false;
}

// Codecs for which some FFmpeg decoder offers hardware acceleration through
// the given device type. For NVDEC this is the CUDA type, for Quick Sync the
// QSV type (provided by the *_qsv decoder wrappers).
QStringList codecsWithHwConfig(AVHWDeviceType type)
{
    struct Entry {
        const char *label;
        AVCodecID id;
    };
    static const Entry kCodecs[] = {
        {"H.264", AV_CODEC_ID_H264},       {"HEVC", AV_CODEC_ID_HEVC},
        {"VP9", AV_CODEC_ID_VP9},          {"AV1", AV_CODEC_ID_AV1},
        {"VP8", AV_CODEC_ID_VP8},          {"MPEG-2", AV_CODEC_ID_MPEG2VIDEO},
        {"VC-1", AV_CODEC_ID_VC1},
    };

    QStringList result;
    for (const Entry &entry : kCodecs) {
        bool found = false;
        void *iterator = nullptr;
        while (!found) {
            const AVCodec *codec = av_codec_iterate(&iterator);
            if (!codec)
                break;
            if (codec->id != entry.id || !av_codec_is_decoder(codec))
                continue;
            for (int i = 0;; ++i) {
                const AVCodecHWConfig *config = avcodec_get_hw_config(codec, i);
                if (!config)
                    break;
                if (config->device_type == type) {
                    found = true;
                    break;
                }
            }
        }
        if (found)
            result << QString::fromLatin1(entry.label);
    }
    return result;
}

OpenResult openDevice(AVHWDeviceType type, const char *device)
{
    OpenResult result;
    AVBufferRef *context = nullptr;
    const int error = av_hwdevice_ctx_create(&context, type, device, nullptr, 0);
    if (error < 0) {
        char message[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(error, message, sizeof(message));
        result.error = QString::fromUtf8(message);
        return result;
    }
    av_buffer_unref(&context);
    result.ok = true;
    return result;
}

} // namespace detail

QString stateLabel(State state)
{
    switch (state) {
    case State::Ok: return QStringLiteral("Verified");
    case State::Warning: return QStringLiteral("Not verified");
    case State::Missing: return QStringLiteral("Missing");
    case State::Info: break;
    }
    return QStringLiteral("Info");
}

QString toText(const Report &report)
{
    QString text;
    text += QStringLiteral("Hardware video decode check\n\n");
    for (const Verdict &verdict : report.verdicts) {
        text += QStringLiteral("[%1] %2\n    %3\n")
                    .arg(stateLabel(verdict.state), -12)
                    .arg(verdict.technology, verdict.summary);
    }

    QString current;
    for (const Row &row : report.rows) {
        if (row.technology != current) {
            current = row.technology;
            text += QStringLiteral("\n%1\n").arg(current);
        }
        text += QStringLiteral("  [%1] %2").arg(stateLabel(row.state), -12).arg(row.check);
        if (!row.detail.isEmpty())
            text += QStringLiteral(": %1").arg(row.detail);
        text += QLatin1Char('\n');
    }
    return text;
}

} // namespace HwProbe
