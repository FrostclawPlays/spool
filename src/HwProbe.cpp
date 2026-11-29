#include "HwProbe.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QtGlobal>

#include <vector>

#ifdef SPOOL_HAVE_LIBVA
#include <fcntl.h>
#include <unistd.h>
#include <va/va.h>
#include <va/va_drm.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/log.h>
}

namespace HwProbe {

namespace {

constexpr quint16 kVendorNvidia = 0x10de;
constexpr quint16 kVendorAmd = 0x1002;
constexpr quint16 kVendorIntel = 0x8086;

struct VaInfo {
    bool opened = false;
    QString vendor;
    QStringList decode;
    QString error;
};

struct Node {
    QString path;
    quint16 vendor = 0;
    quint16 device = 0;
    QString kernelDriver;
    VaInfo va;
};

Row makeRow(const QString &technology, const QString &check, State state, const QString &detail = {})
{
    Row row;
    row.technology = technology;
    row.check = check;
    row.state = state;
    row.detail = detail;
    return row;
}

QString pciId(const Node &node)
{
    return QStringLiteral("%1:%2")
        .arg(node.vendor, 4, 16, QLatin1Char('0'))
        .arg(node.device, 4, 16, QLatin1Char('0'));
}

QString describeNode(const Node &node)
{
    QString text = QStringLiteral("%1, PCI %2").arg(node.path, pciId(node));
    if (!node.kernelDriver.isEmpty())
        text += QStringLiteral(", kernel driver %1").arg(node.kernelDriver);
    return text;
}

// ---------------------------------------------------------------- FFmpeg ----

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

struct OpenResult {
    bool ok = false;
    QString error;
};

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

// --------------------------------------------------------------- system -----

bool libraryLoads(const QString &name, int version)
{
    QLibrary library(name, version);
    const bool ok = library.load();
    if (ok)
        library.unload();
    return ok;
}

quint16 readHexFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    bool ok = false;
    const quint16 value = file.readAll().trimmed().toUShort(&ok, 16);
    return ok ? value : 0;
}

#ifdef SPOOL_HAVE_LIBVA

QString codecForProfile(VAProfile profile)
{
    switch (profile) {
    case VAProfileH264ConstrainedBaseline:
    case VAProfileH264Main:
    case VAProfileH264High:
        return QStringLiteral("H.264");
    case VAProfileHEVCMain:
    case VAProfileHEVCMain10:
        return QStringLiteral("HEVC");
    case VAProfileVP9Profile0:
    case VAProfileVP9Profile2:
        return QStringLiteral("VP9");
    case VAProfileAV1Profile0:
        return QStringLiteral("AV1");
    case VAProfileVP8Version0_3:
        return QStringLiteral("VP8");
    case VAProfileMPEG2Simple:
    case VAProfileMPEG2Main:
        return QStringLiteral("MPEG-2");
    case VAProfileVC1Simple:
    case VAProfileVC1Main:
    case VAProfileVC1Advanced:
        return QStringLiteral("VC-1");
    case VAProfileJPEGBaseline:
        return QStringLiteral("JPEG");
    default:
        break;
    }
    return {};
}

VaInfo probeVaapi(const QString &path)
{
    VaInfo info;
    const int fd = ::open(path.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        info.error = QStringLiteral("cannot open %1").arg(path);
        return info;
    }

    VADisplay display = vaGetDisplayDRM(fd);
    if (!display) {
        info.error = QStringLiteral("libva could not use this render node");
        ::close(fd);
        return info;
    }

    int major = 0;
    int minor = 0;
    const VAStatus status = vaInitialize(display, &major, &minor);
    if (status != VA_STATUS_SUCCESS) {
        info.error = QString::fromUtf8(vaErrorStr(status));
        ::close(fd);
        return info;
    }

    info.opened = true;
    const char *vendor = vaQueryVendorString(display);
    info.vendor = vendor ? QString::fromUtf8(vendor) : QString();

    std::vector<VAProfile> profiles(static_cast<size_t>(vaMaxNumProfiles(display)));
    int profileCount = 0;
    if (vaQueryConfigProfiles(display, profiles.data(), &profileCount) == VA_STATUS_SUCCESS) {
        QSet<QString> codecs;
        for (int i = 0; i < profileCount; ++i) {
            const QString codec = codecForProfile(profiles[static_cast<size_t>(i)]);
            if (codec.isEmpty())
                continue;
            std::vector<VAEntrypoint> entrypoints(static_cast<size_t>(vaMaxNumEntrypoints(display)));
            int entrypointCount = 0;
            if (vaQueryConfigEntrypoints(display, profiles[static_cast<size_t>(i)], entrypoints.data(),
                                         &entrypointCount) != VA_STATUS_SUCCESS)
                continue;
            for (int j = 0; j < entrypointCount; ++j) {
                if (entrypoints[static_cast<size_t>(j)] == VAEntrypointVLD)
                    codecs.insert(codec);
            }
        }
        static const QStringList order = {"H.264", "HEVC", "VP9", "AV1", "VP8", "MPEG-2", "VC-1", "JPEG"};
        for (const QString &codec : order) {
            if (codecs.contains(codec))
                info.decode << codec;
        }
    }

    vaTerminate(display);
    ::close(fd);
    return info;
}

#else

VaInfo probeVaapi(const QString &)
{
    VaInfo info;
    info.error = QStringLiteral("Spool was built without libva, so decode profiles cannot be listed");
    return info;
}

#endif

QVector<Node> scanRenderNodes()
{
    QVector<Node> nodes;
    const QDir drm(QStringLiteral("/sys/class/drm"));
    const QStringList names = drm.entryList({QStringLiteral("renderD*")}, QDir::Dirs | QDir::NoDotAndDotDot,
                                            QDir::Name);
    for (const QString &name : names) {
        Node node;
        node.path = QStringLiteral("/dev/dri/") + name;
        const QString device = drm.filePath(name) + QStringLiteral("/device");
        node.vendor = readHexFile(device + QStringLiteral("/vendor"));
        node.device = readHexFile(device + QStringLiteral("/device"));
        node.kernelDriver = QFileInfo(device + QStringLiteral("/driver")).symLinkTarget().section('/', -1);
        if (node.vendor == 0)
            continue;
        // Only Intel and AMD GPUs have VA-API drivers that Spool reports on. Opening
        // VA-API on an NVIDIA node makes the iHD driver print errors for a device it
        // cannot use, so those nodes are left alone.
        if (node.vendor == kVendorIntel || node.vendor == kVendorAmd)
            node.va = probeVaapi(node.path);
        nodes.push_back(node);
    }
    return nodes;
}

QVector<Node> nodesFor(const QVector<Node> &nodes, quint16 vendor)
{
    QVector<Node> result;
    for (const Node &node : nodes) {
        if (node.vendor == vendor)
            result.push_back(node);
    }
    return result;
}

// -------------------------------------------------------------- helpers -----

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

QString nvdecPackageHint()
{
    return QStringLiteral("the driver's NVDEC package: xorg-x11-drv-nvidia-cuda-libs on Fedora, libnvidia-decode on Debian and Ubuntu, "
                          "nvidia-utils on Arch, nvidia-video-G06 or newer on openSUSE");
}

QString vaDetail(const Node &node)
{
    if (!node.va.opened)
        return QStringLiteral("could not open VA-API: %1").arg(node.va.error);
    const QString profiles = node.va.decode.isEmpty() ? QStringLiteral("none")
                                                      : node.va.decode.join(QStringLiteral(", "));
    return QStringLiteral("%1; decodes: %2").arg(node.va.vendor, profiles);
}

} // namespace

// A Mesa VA-API vendor string looks like
// "Mesa Gallium driver 26.2.6 for AMD Radeon RX 6600 (radeonsi, navi23, LLVM 20.1, DRM 3.64)".
static QString amdCodenameFromVendorString(const QString &vendorString)
{
    static const QRegularExpression pattern(QStringLiteral("radeonsi,\\s*([A-Za-z0-9_]+)"));
    const QRegularExpressionMatch match = pattern.match(vendorString);
    return match.hasMatch() ? match.captured(1).toLower() : QString();
}

// Returns "UVD", "VCN", or an empty string when the codename is not recognized.
static QString amdVideoBlock(const QString &codename)
{
    const QString name = codename.toLower();
    if (name.isEmpty())
        return {};

    // GCN generations up to and including Vega 10/12/20 decode with UVD.
    static const QSet<QString> uvd = {
        "tahiti",   "pitcairn", "verde",     "oland",     "hainan",    "bonaire", "kaveri",
        "kabini",   "hawaii",   "mullins",   "tonga",     "iceland",   "carrizo", "stoney",
        "fiji",     "polaris10", "polaris11", "polaris12", "vegam",     "vega10",  "vega12",
        "vega20",
    };
    if (uvd.contains(name))
        return QStringLiteral("UVD");

    // Raven and newer APUs, and RDNA graphics cards, decode with VCN.
    static const QStringList vcnPrefixes = {
        "raven", "picasso", "renoir", "navi",   "sienna",   "navy",    "dimgrey", "beige",
        "yellow", "vangogh", "rembrandt", "raphael", "phoenix", "mendocino", "hawk",  "strix",
        "gfx1",
    };
    for (const QString &prefix : vcnPrefixes) {
        if (name.startsWith(prefix))
            return QStringLiteral("VCN");
    }
    return {};
}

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

Report run(const QMap<QString, bool> &mpvHwdec)
{
    // libva prints informational lines to stderr unless told otherwise.
    if (!qEnvironmentVariableIsSet("LIBVA_MESSAGING_LEVEL"))
        qputenv("LIBVA_MESSAGING_LEVEL", "1");

    const int previousLogLevel = av_log_get_level();
    av_log_set_level(AV_LOG_QUIET);

    Report report;
    const QVector<Node> nodes = scanRenderNodes();

    // ------------------------------------------------------------- NVDEC ----
    {
        const QString tech = QStringLiteral("NVIDIA NVDEC");
        const bool buildHasCuda = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_CUDA);
        const QStringList codecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_CUDA);
        bool mpvOk = false;
        const Row mpv = mpvRow(tech, mpvHwdec, QStringLiteral("nvdec"), &mpvOk);

        const bool hasCudaLib = libraryLoads(QStringLiteral("cuda"), 1);
        const bool hasCuvidLib = libraryLoads(QStringLiteral("nvcuvid"), 1);
        const OpenResult device = hasCudaLib ? openDevice(AV_HWDEVICE_TYPE_CUDA, nullptr) : OpenResult();
        const QVector<Node> gpus = nodesFor(nodes, kVendorNvidia);

        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has CUDA device support"), fromBool(buildHasCuda),
                                      buildHasCuda ? QString() : QStringLiteral("this FFmpeg was built without CUDA/NVDEC")));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg NVDEC codecs"), fromBool(!codecs.isEmpty()),
                                      codecs.join(QStringLiteral(", "))));
        report.rows.push_back(mpv);
        report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA driver library (libcuda.so.1)"),
                                      hasCudaLib ? State::Ok : State::Warning,
                                      hasCudaLib ? QString() : QStringLiteral("not found: install the NVIDIA proprietary driver")));
        report.rows.push_back(makeRow(tech, QStringLiteral("NVDEC library (libnvcuvid.so.1)"),
                                      hasCuvidLib ? State::Ok : State::Warning,
                                      hasCuvidLib ? QString()
                                                  : QStringLiteral("not found: install ") + nvdecPackageHint()));
        report.rows.push_back(makeRow(tech, QStringLiteral("CUDA device opened through FFmpeg"),
                                      device.ok ? State::Ok : State::Warning,
                                      device.ok ? QString() : (hasCudaLib ? device.error : QStringLiteral("skipped, no libcuda"))));
        for (const Node &gpu : gpus)
            report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA GPU"), State::Info, describeNode(gpu)));
        if (gpus.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA GPU"), State::Info,
                                          QStringLiteral("no NVIDIA DRM render node (normal with the proprietary driver unless nvidia-drm modeset is on)")));

        if (!buildHasCuda || codecs.isEmpty() || !mpvOk) {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("The software stack lacks NVDEC support (FFmpeg or libmpv). Install an FFmpeg built with NVDEC support; on Fedora that is RPM Fusion's full ffmpeg."));
        } else if (device.ok && hasCuvidLib) {
            addVerdict(report, tech, State::Ok,
                       QStringLiteral("Verified: a CUDA device opens and libnvcuvid is present. FFmpeg offers NVDEC for %1; the GPU generation decides which of these it can decode.")
                           .arg(codecs.join(QStringLiteral(", "))));
        } else if (!hasCudaLib && gpus.isEmpty()) {
            addVerdict(report, tech, State::Warning,
                       QStringLiteral("Software stack is ready, but no NVIDIA GPU or driver was found on this machine."));
        } else if (!hasCuvidLib) {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("NVIDIA driver found, but libnvcuvid.so.1 is missing. Install ") + nvdecPackageHint() + QStringLiteral("."));
        } else {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("The CUDA device failed to open: %1").arg(device.error));
        }
    }

    // -------------------------------------------------------- Quick Sync ----
    {
        const QString tech = QStringLiteral("Intel Quick Sync Video");
        const bool buildHasQsv = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_QSV);
        const QStringList codecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_QSV);
        bool mpvOk = false;
        const Row mpv = mpvRow(tech, mpvHwdec, QStringLiteral("qsv"), &mpvOk);

        const bool hasVpl = libraryLoads(QStringLiteral("vpl"), 2) || libraryLoads(QStringLiteral("mfx"), 1);
        const QVector<Node> gpus = nodesFor(nodes, kVendorIntel);
        const OpenResult device = (buildHasQsv && hasVpl && !gpus.isEmpty()) ? openDevice(AV_HWDEVICE_TYPE_QSV, "auto")
                                                                                : OpenResult();

        // Quick Sync reaches the same media engine through two software paths:
        // native QSV (FFmpeg's libvpl wrapper) and VA-API (Intel's iHD driver).
        const bool buildHasVaapi = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_VAAPI);
        const bool hasLibva = libraryLoads(QStringLiteral("va"), 2) && libraryLoads(QStringLiteral("va-drm"), 2);
        const bool mpvVaapi = mpvHwdec.isEmpty() || mpvHwdec.value(QStringLiteral("vaapi"), false);
        const bool vaStackOk = buildHasVaapi && hasLibva && mpvVaapi;
        const bool qsvStackOk = buildHasQsv && !codecs.isEmpty() && mpvOk && hasVpl;

        // The native path rows are warnings, not errors, because VA-API can stand in.
        const auto native = [](bool ok) { return ok ? State::Ok : State::Warning; };
        const QString vaFallback = QStringLiteral("; Quick Sync can still decode through VA-API");

        QStringList qsvLacks;
        if (!buildHasQsv)
            qsvLacks << QStringLiteral("this FFmpeg was built without libvpl");
        else if (codecs.isEmpty())
            qsvLacks << QStringLiteral("this FFmpeg has no QSV decoders");
        if (!mpvOk)
            qsvLacks << QStringLiteral("libmpv was built without the qsv hwdec");
        if (!hasVpl)
            qsvLacks << QStringLiteral("the oneVPL runtime is not installed");
        const QString qsvLacksText = qsvLacks.join(QStringLiteral(", "));

        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has QSV device support (native path)"),
                                      native(buildHasQsv),
                                      buildHasQsv ? QString()
                                                  : QStringLiteral("this FFmpeg was built without libvpl") + vaFallback));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg QSV decoders (native path)"), native(!codecs.isEmpty()),
                                      codecs.join(QStringLiteral(", "))));
        Row mpvQsvRow = mpv;
        if (mpvQsvRow.state == State::Missing)
            mpvQsvRow.state = State::Warning;
        report.rows.push_back(mpvQsvRow);
        report.rows.push_back(makeRow(tech, QStringLiteral("oneVPL runtime (libvpl.so.2 or libmfx.so.1)"), native(hasVpl),
                                      hasVpl ? QString()
                                             : QStringLiteral("not found: install the oneVPL runtime (libvpl and intel-vpl-gpu-rt on Fedora, libvpl2 and libmfx-gen1.2 on Debian and Ubuntu, "
                                                            "libvpl and vpl-gpu-rt on Arch, libvpl2 and libmfx-gen1_2 on openSUSE)") + vaFallback));
        report.rows.push_back(makeRow(tech, QStringLiteral("VA-API stack (FFmpeg, libmpv, libva)"), fromBool(vaStackOk),
                                      vaStackOk ? QString()
                                                : QStringLiteral("FFmpeg VA-API, libmpv vaapi, or libva is missing")));

        QStringList vaCodecs;
        QString vaError;
        for (const Node &gpu : gpus) {
            report.rows.push_back(makeRow(tech, QStringLiteral("Intel GPU"), State::Info, describeNode(gpu)));
            report.rows.push_back(makeRow(tech, QStringLiteral("VA-API on this GPU (iHD)"),
                                          gpu.va.opened && !gpu.va.decode.isEmpty() ? State::Ok : State::Warning,
                                          vaDetail(gpu)));
            if (gpu.va.opened && !gpu.va.decode.isEmpty()) {
                for (const QString &codec : gpu.va.decode) {
                    if (!vaCodecs.contains(codec))
                        vaCodecs << codec;
                }
            } else {
                vaError = gpu.va.opened ? QStringLiteral("VA-API lists no decode profiles") : gpu.va.error;
            }
        }
        if (gpus.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("Intel GPU"), State::Info, QStringLiteral("none found")));
        else
            report.rows.push_back(makeRow(tech, QStringLiteral("QSV device opened through FFmpeg (native path)"),
                                          native(device.ok),
                                          device.ok ? QString() : (device.error.isEmpty() ? qsvLacksText : device.error)));

        const QString codecList = vaCodecs.join(QStringLiteral(", "));
        if (gpus.isEmpty()) {
            if (qsvStackOk) {
                addVerdict(report, tech, State::Warning,
                           QStringLiteral("Software stack is ready (native QSV), but no Intel GPU was found on this machine, so Quick Sync decode cannot be exercised here."));
            } else if (vaStackOk) {
                addVerdict(report, tech, State::Warning,
                           QStringLiteral("Native QSV is unavailable (%1), but the VA-API path to Quick Sync is ready. No Intel GPU was found on this machine to test it.")
                               .arg(qsvLacksText));
            } else {
                addVerdict(report, tech, State::Missing,
                           QStringLiteral("Neither native QSV (%1) nor VA-API is ready.").arg(qsvLacksText));
            }
        } else if (qsvStackOk && device.ok) {
            QString summary = QStringLiteral("Verified: a native QSV device opens on the Intel GPU. FFmpeg offers QSV decoders for %1.")
                                  .arg(codecs.join(QStringLiteral(", ")));
            if (!vaCodecs.isEmpty()) {
                summary += QStringLiteral(" The GPU's VA-API driver lists hardware decode for %1.").arg(codecList);
            }
            addVerdict(report, tech, State::Ok, summary);
        } else if (vaStackOk && !vaCodecs.isEmpty()) {
            const QString nativeState = qsvStackOk ? QStringLiteral("failing (%1)").arg(device.error)
                                                   : QStringLiteral("unavailable (%1)").arg(qsvLacksText);
            addVerdict(report, tech, State::Ok,
                       QStringLiteral("Verified through VA-API (iHD): the Intel GPU decodes %1. Native QSV is %2. Choose Hardware Decoder > VA-API.")
                           .arg(codecList, nativeState));
        } else {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("An Intel GPU is present, but neither native QSV nor VA-API could decode: %1")
                           .arg(vaError.isEmpty() ? qsvLacksText : vaError));
        }
    }

    // ------------------------------------------------------ AMD UVD / VCN ---
    {
        const QString tech = QStringLiteral("AMD UVD and VCN (VA-API)");
        const bool buildHasVaapi = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_VAAPI);
        const QStringList codecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_VAAPI);
        bool mpvOk = false;
        const Row mpv = mpvRow(tech, mpvHwdec, QStringLiteral("vaapi"), &mpvOk);
        bool vdpauOk = false;
        const Row mpvVdpau = mpvRow(tech, mpvHwdec, QStringLiteral("vdpau"), &vdpauOk);
        const bool hasLibva = libraryLoads(QStringLiteral("va"), 2) && libraryLoads(QStringLiteral("va-drm"), 2);
        const QVector<Node> gpus = nodesFor(nodes, kVendorAmd);

        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has VA-API device support"), fromBool(buildHasVaapi),
                                      buildHasVaapi ? QString() : QStringLiteral("this FFmpeg was built without VA-API")));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg VA-API codecs"), fromBool(!codecs.isEmpty()),
                                      codecs.join(QStringLiteral(", "))));
        report.rows.push_back(mpv);
        report.rows.push_back(makeRow(tech, QStringLiteral("libva and libva-drm"), fromBool(hasLibva),
                                      hasLibva ? QString() : QStringLiteral("not found: install libva")));
        report.rows.push_back(mpvVdpau);
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has VDPAU device support"),
                                      ffmpegHasDeviceType(AV_HWDEVICE_TYPE_VDPAU) ? State::Ok : State::Info,
                                      QStringLiteral("alternative path for older AMD GPUs; Mesa may not ship it")));

        bool anyUvd = false;
        bool anyVcn = false;
        bool anyDecoding = false;
        QString problem;
        for (const Node &gpu : gpus) {
            const QString block = amdVideoBlock(amdCodenameFromVendorString(gpu.va.vendor));
            report.rows.push_back(makeRow(tech, QStringLiteral("AMD GPU"), State::Info, describeNode(gpu)));
            const bool hasH264 = gpu.va.decode.contains(QStringLiteral("H.264"));
            const bool hasHevc = gpu.va.decode.contains(QStringLiteral("HEVC"));
            QString detail = vaDetail(gpu);
            if (!block.isEmpty())
                detail += QStringLiteral("; video engine: %1 (inferred from the Mesa codename)").arg(block);
            State state = gpu.va.opened && !gpu.va.decode.isEmpty() ? State::Ok : State::Missing;
            if (state == State::Ok && (!hasH264 || !hasHevc)) {
                state = State::Warning;
                detail += QStringLiteral("; H.264 or HEVC missing from Mesa's VA-API driver (Fedora needs mesa-va-drivers-freeworld from RPM Fusion, openSUSE needs Mesa from Packman)");
            }
            report.rows.push_back(makeRow(tech, QStringLiteral("VA-API on this GPU (radeonsi)"), state, detail));

            if (gpu.va.opened && !gpu.va.decode.isEmpty()) {
                anyDecoding = true;
                anyUvd = anyUvd || block == QLatin1String("UVD");
                anyVcn = anyVcn || block == QLatin1String("VCN");
            } else {
                problem = gpu.va.opened ? QStringLiteral("VA-API lists no decode profiles") : gpu.va.error;
            }
        }
        if (gpus.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("AMD GPU"), State::Info, QStringLiteral("none found")));

        const bool stackOk = buildHasVaapi && !codecs.isEmpty() && mpvOk && hasLibva;
        const auto verdictFor = [&](const QString &engine, bool engineFound) {
            const QString name = QStringLiteral("AMD %1").arg(engine);
            if (!stackOk) {
                addVerdict(report, name, State::Missing,
                           QStringLiteral("The software stack lacks VA-API support (FFmpeg, libmpv vaapi, or libva)."));
            } else if (gpus.isEmpty()) {
                addVerdict(report, name, State::Warning,
                           QStringLiteral("Software stack is ready (FFmpeg VA-API, libmpv vaapi, libva), but this machine has no AMD GPU, so %1 decode cannot be exercised here.")
                               .arg(engine));
            } else if (engineFound) {
                addVerdict(report, name, State::Ok,
                           QStringLiteral("Verified: VA-API on the AMD GPU lists decode profiles for this engine."));
            } else if (anyDecoding) {
                addVerdict(report, name, State::Info,
                           QStringLiteral("The AMD GPU in this machine uses the other video engine, so %1 is not applicable here.")
                               .arg(engine));
            } else {
                addVerdict(report, name, State::Missing,
                           QStringLiteral("An AMD GPU is present but VA-API decode failed: %1. Install mesa-va-drivers-freeworld.")
                               .arg(problem));
            }
        };
        verdictFor(QStringLiteral("UVD"), anyUvd);
        verdictFor(QStringLiteral("VCN"), anyVcn);
    }

    av_log_set_level(previousLogLevel);
    return report;
}

} // namespace HwProbe
