#include "HwProbe.h"

#include "HwProbeShared.h"

#include <QSet>
#include <QStringList>
#include <QVector>

#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/log.h>
}

// The Windows version of the hardware check. NVDEC and Quick Sync work as on
// Linux, through FFmpeg and libmpv. AMD has no VA-API on Windows: its driver
// offers UVD and VCN, like every other vendor's decoder, through Direct3D 11 video
// (D3D11VA), so the check asks Direct3D 11 which codecs each GPU decodes.
namespace HwProbe {

using namespace detail;

namespace {

constexpr quint16 kVendorNvidia = 0x10de;
constexpr quint16 kVendorAmd = 0x1002;
constexpr quint16 kVendorIntel = 0x8086;

struct Gpu {
    QString name;
    quint16 vendor = 0;
    quint16 device = 0;
    bool opened = false;  // Direct3D 11 made a device with video support on this GPU
    QStringList decode;   // codecs this GPU decodes in hardware, in a fixed order
    QString error;
};

// The decoder profiles Direct3D 11 reports, by the codec they decode. The values
// are those of d3d11.h and dxva.h, repeated here so that the build does not need
// the import library to carry them.
struct Profile {
    const char *codec;
    GUID guid;
};

const Profile kProfiles[] = {
    {"H.264", {0x1b81be68, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}}},   // D3D11_DECODER_PROFILE_H264_VLD_NOFGT
    {"H.264", {0x1b81be69, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}}},   // D3D11_DECODER_PROFILE_H264_VLD_FGT
    {"HEVC", {0x5b11d51b, 0x2f4c, 0x4452, {0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0}}},   // D3D11_DECODER_PROFILE_HEVC_VLD_MAIN
    {"HEVC", {0x107af0e0, 0xef1a, 0x4d19, {0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13}}},   // D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10
    {"VP9", {0x463707f8, 0xa1d0, 0x4585, {0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e}}},   // D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0
    {"VP9", {0xa4c749ef, 0x6ecf, 0x48aa, {0x84, 0x48, 0x50, 0xa7, 0xa1, 0x16, 0x5f, 0xf7}}},   // D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2
    {"AV1", {0xb8be4ccb, 0xcf53, 0x46ba, {0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a}}},   // DXVA_ModeAV1_VLD_Profile0
    {"VP8", {0x90b899ea, 0x3a62, 0x4705, {0x88, 0xb3, 0x8d, 0xf0, 0x4b, 0x27, 0x44, 0xe7}}},   // D3D11_DECODER_PROFILE_VP8_VLD
    {"MPEG-2", {0xee27417f, 0x5e28, 0x4e65, {0xbe, 0xea, 0x1d, 0x26, 0xb5, 0x08, 0xad, 0xc9}}},   // D3D11_DECODER_PROFILE_MPEG2_VLD
    {"MPEG-2", {0x86695f12, 0x340e, 0x4f04, {0x9f, 0xd3, 0x92, 0x53, 0xdd, 0x32, 0x74, 0x60}}},   // D3D11_DECODER_PROFILE_MPEG2and1_VLD
    {"VC-1", {0x1b81bea3, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}}},   // D3D11_DECODER_PROFILE_VC1_VLD
    {"VC-1", {0x1b81bea4, 0xa0c7, 0x11d3, {0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5}}},   // D3D11_DECODER_PROFILE_VC1_D2010
};

QString codecForProfile(const GUID &guid)
{
    for (const Profile &profile : kProfiles) {
        if (IsEqualGUID(profile.guid, guid))
            return QString::fromLatin1(profile.codec);
    }
    return {};
}

QString hresultText(HRESULT result)
{
    return QStringLiteral("error 0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
}

void probeDecode(IDXGIAdapter1 *adapter, Gpu *gpu)
{
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    D3D_FEATURE_LEVEL level{};
    const HRESULT created = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                              D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                              &device, &level, &context);
    if (FAILED(created)) {
        gpu->error = QStringLiteral("Direct3D 11 could not use this GPU (%1)").arg(hresultText(created));
        return;
    }

    ID3D11VideoDevice *video = nullptr;
    if (FAILED(device->QueryInterface(IID_ID3D11VideoDevice, reinterpret_cast<void **>(&video))) || !video) {
        gpu->error = QStringLiteral("the driver has no Direct3D 11 video decoding");
    } else {
        gpu->opened = true;
        QSet<QString> codecs;
        const UINT count = video->GetVideoDecoderProfileCount();
        for (UINT i = 0; i < count; ++i) {
            GUID guid{};
            if (FAILED(video->GetVideoDecoderProfile(i, &guid)))
                continue;
            const QString codec = codecForProfile(guid);
            if (!codec.isEmpty())
                codecs.insert(codec);
        }
        static const QStringList order = {"H.264", "HEVC", "VP9", "AV1", "VP8", "MPEG-2", "VC-1"};
        for (const QString &codec : order) {
            if (codecs.contains(codec))
                gpu->decode << codec;
        }
        video->Release();
    }
    context->Release();
    device->Release();
}

// Every hardware GPU that Windows knows. Software adapters, such as the Microsoft
// Basic Render Driver, decode nothing in hardware and are left out.
QVector<Gpu> scanGpus()
{
    QVector<Gpu> gpus;
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_IDXGIFactory1, reinterpret_cast<void **>(&factory))) || !factory)
        return gpus;

    for (UINT index = 0;; ++index) {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter)
            break;
        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) && !(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            Gpu gpu;
            gpu.name = QString::fromWCharArray(description.Description).trimmed();
            gpu.vendor = static_cast<quint16>(description.VendorId);
            gpu.device = static_cast<quint16>(description.DeviceId);
            probeDecode(adapter, &gpu);
            gpus.push_back(gpu);
        }
        adapter->Release();
    }
    factory->Release();
    return gpus;
}

QVector<Gpu> gpusFor(const QVector<Gpu> &gpus, quint16 vendor)
{
    QVector<Gpu> result;
    for (const Gpu &gpu : gpus) {
        if (gpu.vendor == vendor)
            result.push_back(gpu);
    }
    return result;
}

QString describeGpu(const Gpu &gpu)
{
    return QStringLiteral("%1, PCI %2:%3")
        .arg(gpu.name)
        .arg(gpu.vendor, 4, 16, QLatin1Char('0'))
        .arg(gpu.device, 4, 16, QLatin1Char('0'));
}

QString d3dDetail(const Gpu &gpu)
{
    if (!gpu.opened)
        return QStringLiteral("could not open Direct3D 11 video: %1").arg(gpu.error);
    const QString profiles = gpu.decode.isEmpty() ? QStringLiteral("none") : gpu.decode.join(QStringLiteral(", "));
    return QStringLiteral("decodes: %1").arg(profiles);
}

bool decodes(const Gpu &gpu)
{
    return gpu.opened && !gpu.decode.isEmpty();
}

QString nvdecDriverHint()
{
    return QStringLiteral("the NVIDIA graphics driver (GeForce, Studio, or RTX Enterprise), which carries nvcuda.dll and nvcuvid.dll");
}

} // namespace

Report run(const QMap<QString, bool> &mpvHwdec)
{
    const int previousLogLevel = av_log_get_level();
    av_log_set_level(AV_LOG_QUIET);

    Report report;
    const QVector<Gpu> gpus = scanGpus();

    // The Direct3D 11 path is shared by all three vendors.
    const bool buildHasD3d11 = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_D3D11VA);
    const QStringList d3dCodecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_D3D11VA);

    // ------------------------------------------------------------- NVDEC ----
    {
        const QString tech = QStringLiteral("NVIDIA NVDEC");
        const bool buildHasCuda = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_CUDA);
        const QStringList codecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_CUDA);
        bool mpvOk = false;
        const Row mpv = mpvRow(tech, mpvHwdec, QStringLiteral("nvdec"), &mpvOk);

        const bool hasCudaLib = libraryLoads(QStringLiteral("nvcuda"));
        const bool hasCuvidLib = libraryLoads(QStringLiteral("nvcuvid"));
        const OpenResult device = hasCudaLib ? openDevice(AV_HWDEVICE_TYPE_CUDA, nullptr) : OpenResult();
        const QVector<Gpu> nvidia = gpusFor(gpus, kVendorNvidia);

        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has CUDA device support"), fromBool(buildHasCuda),
                                      buildHasCuda ? QString() : QStringLiteral("this FFmpeg was built without CUDA/NVDEC")));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg NVDEC codecs"), fromBool(!codecs.isEmpty()),
                                      codecs.join(QStringLiteral(", "))));
        report.rows.push_back(mpv);
        report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA driver library (nvcuda.dll)"),
                                      hasCudaLib ? State::Ok : State::Warning,
                                      hasCudaLib ? QString() : QStringLiteral("not found: install the NVIDIA graphics driver")));
        report.rows.push_back(makeRow(tech, QStringLiteral("NVDEC library (nvcuvid.dll)"),
                                      hasCuvidLib ? State::Ok : State::Warning,
                                      hasCuvidLib ? QString() : QStringLiteral("not found: install or update ") + nvdecDriverHint()));
        report.rows.push_back(makeRow(tech, QStringLiteral("CUDA device opened through FFmpeg"),
                                      device.ok ? State::Ok : State::Warning,
                                      device.ok ? QString() : (hasCudaLib ? device.error : QStringLiteral("skipped, no nvcuda.dll"))));
        for (const Gpu &gpu : nvidia)
            report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA GPU"), State::Info, describeGpu(gpu)));
        if (nvidia.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("NVIDIA GPU"), State::Info, QStringLiteral("none found")));

        if (!buildHasCuda || codecs.isEmpty() || !mpvOk) {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("The FFmpeg or libmpv that came with Spool lacks NVDEC support. Reinstall Spool, and report this if it stays."));
        } else if (device.ok && hasCuvidLib) {
            addVerdict(report, tech, State::Ok,
                       QStringLiteral("Verified: a CUDA device opens and nvcuvid.dll is present. FFmpeg offers NVDEC for %1; the GPU generation decides which of these it can decode.")
                           .arg(codecs.join(QStringLiteral(", "))));
        } else if (!hasCudaLib && nvidia.isEmpty()) {
            addVerdict(report, tech, State::Warning,
                       QStringLiteral("Software stack is ready, but no NVIDIA GPU or driver was found on this machine."));
        } else if (!hasCuvidLib) {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("An NVIDIA GPU or driver was found, but nvcuvid.dll is missing. Install or update ") + nvdecDriverHint() + QStringLiteral("."));
        } else {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("The CUDA device failed to open: %1").arg(device.error));
        }
    }

    // The Direct3D 11 path in the libmpv build. mpv names it d3d11va, and its
    // copy-back variant d3d11va-copy.
    bool mpvD3d11 = false;
    bool mpvD3d11Copy = false;
    if (mpvHwdec.isEmpty()) {
        mpvD3d11 = mpvD3d11Copy = true;
    } else {
        mpvD3d11 = mpvHwdec.value(QStringLiteral("d3d11va"), false);
        mpvD3d11Copy = mpvHwdec.value(QStringLiteral("d3d11va-copy"), false);
    }
    const bool d3dStackOk = buildHasD3d11 && !d3dCodecs.isEmpty() && (mpvD3d11 || mpvD3d11Copy);
    const auto d3dRows = [&](const QString &tech) {
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has D3D11VA device support"), fromBool(buildHasD3d11),
                                      buildHasD3d11 ? QString() : QStringLiteral("this FFmpeg was built without D3D11VA")));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg D3D11VA codecs"), fromBool(!d3dCodecs.isEmpty()),
                                      d3dCodecs.join(QStringLiteral(", "))));
        bool accepted = false;
        report.rows.push_back(mpvRow(tech, mpvHwdec, QStringLiteral("d3d11va"), &accepted));
    };

    // -------------------------------------------------------- Quick Sync ----
    {
        const QString tech = QStringLiteral("Intel Quick Sync Video");
        const bool buildHasQsv = ffmpegHasDeviceType(AV_HWDEVICE_TYPE_QSV);
        const QStringList codecs = codecsWithHwConfig(AV_HWDEVICE_TYPE_QSV);
        bool mpvOk = false;
        const Row mpv = mpvRow(tech, mpvHwdec, QStringLiteral("qsv"), &mpvOk);

        const QVector<Gpu> intel = gpusFor(gpus, kVendorIntel);
        const OpenResult device = (buildHasQsv && !intel.isEmpty()) ? openDevice(AV_HWDEVICE_TYPE_QSV, "auto")
                                                                      : OpenResult();
        const bool qsvStackOk = buildHasQsv && !codecs.isEmpty() && mpvOk;

        // Quick Sync reaches the same media engine through two software paths: native
        // QSV (FFmpeg's libvpl wrapper) and Direct3D 11. The native rows are warnings,
        // because Direct3D 11 can stand in.
        const auto native = [](bool ok) { return ok ? State::Ok : State::Warning; };
        const QString d3dFallback = QStringLiteral("; Quick Sync can still decode through Direct3D 11");

        QStringList qsvLacks;
        if (!buildHasQsv)
            qsvLacks << QStringLiteral("this FFmpeg was built without libvpl");
        else if (codecs.isEmpty())
            qsvLacks << QStringLiteral("this FFmpeg has no QSV decoders");
        if (!mpvOk)
            qsvLacks << QStringLiteral("libmpv was built without the qsv hwdec");
        const QString qsvLacksText = qsvLacks.join(QStringLiteral(", "));

        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg has QSV device support (native path)"),
                                      native(buildHasQsv),
                                      buildHasQsv ? QString()
                                                  : QStringLiteral("this FFmpeg was built without libvpl") + d3dFallback));
        report.rows.push_back(makeRow(tech, QStringLiteral("FFmpeg QSV decoders (native path)"), native(!codecs.isEmpty()),
                                      codecs.join(QStringLiteral(", "))));
        Row mpvQsvRow = mpv;
        if (mpvQsvRow.state == State::Missing)
            mpvQsvRow.state = State::Warning;
        report.rows.push_back(mpvQsvRow);
        report.rows.push_back(makeRow(tech, QStringLiteral("Direct3D 11 stack (FFmpeg, libmpv)"), fromBool(d3dStackOk),
                                      d3dStackOk ? QString() : QStringLiteral("FFmpeg D3D11VA or libmpv d3d11va is missing")));

        QStringList d3dGpuCodecs;
        QString d3dError;
        for (const Gpu &gpu : intel) {
            report.rows.push_back(makeRow(tech, QStringLiteral("Intel GPU"), State::Info, describeGpu(gpu)));
            report.rows.push_back(makeRow(tech, QStringLiteral("Direct3D 11 video decode on this GPU"),
                                          decodes(gpu) ? State::Ok : State::Warning, d3dDetail(gpu)));
            if (decodes(gpu)) {
                for (const QString &codec : gpu.decode) {
                    if (!d3dGpuCodecs.contains(codec))
                        d3dGpuCodecs << codec;
                }
            } else {
                d3dError = gpu.opened ? QStringLiteral("Direct3D 11 lists no decode profiles") : gpu.error;
            }
        }
        if (intel.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("Intel GPU"), State::Info, QStringLiteral("none found")));
        else
            report.rows.push_back(makeRow(tech, QStringLiteral("QSV device opened through FFmpeg (native path)"),
                                          native(device.ok),
                                          device.ok ? QString() : (device.error.isEmpty() ? qsvLacksText : device.error)));

        const QString codecList = d3dGpuCodecs.join(QStringLiteral(", "));
        if (intel.isEmpty()) {
            if (qsvStackOk) {
                addVerdict(report, tech, State::Warning,
                           QStringLiteral("Software stack is ready (native QSV), but no Intel GPU was found on this machine, so Quick Sync decode cannot be exercised here."));
            } else if (d3dStackOk) {
                addVerdict(report, tech, State::Warning,
                           QStringLiteral("Native QSV is unavailable (%1), but the Direct3D 11 path to Quick Sync is ready. No Intel GPU was found on this machine to test it.")
                               .arg(qsvLacksText));
            } else {
                addVerdict(report, tech, State::Missing,
                           QStringLiteral("Neither native QSV (%1) nor Direct3D 11 is ready.").arg(qsvLacksText));
            }
        } else if (qsvStackOk && device.ok) {
            QString summary = QStringLiteral("Verified: a native QSV device opens on the Intel GPU. FFmpeg offers QSV decoders for %1.")
                                  .arg(codecs.join(QStringLiteral(", ")));
            if (!d3dGpuCodecs.isEmpty())
                summary += QStringLiteral(" The GPU's Direct3D 11 driver lists hardware decode for %1.").arg(codecList);
            addVerdict(report, tech, State::Ok, summary);
        } else if (d3dStackOk && !d3dGpuCodecs.isEmpty()) {
            const QString nativeState = qsvStackOk ? QStringLiteral("failing (%1)").arg(device.error)
                                                   : QStringLiteral("unavailable (%1)").arg(qsvLacksText);
            addVerdict(report, tech, State::Ok,
                       QStringLiteral("Verified through Direct3D 11: the Intel GPU decodes %1. Native QSV is %2. Choose Hardware Decoder > Direct3D 11.")
                           .arg(codecList, nativeState));
        } else {
            addVerdict(report, tech, State::Missing,
                       QStringLiteral("An Intel GPU is present, but neither native QSV nor Direct3D 11 could decode: %1")
                           .arg(d3dError.isEmpty() ? qsvLacksText : d3dError));
        }
    }

    // ------------------------------------------------------ AMD UVD / VCN ---
    {
        const QString tech = QStringLiteral("AMD UVD and VCN (Direct3D 11)");
        const QVector<Gpu> amd = gpusFor(gpus, kVendorAmd);

        d3dRows(tech);
        report.rows.push_back(makeRow(tech, QStringLiteral("Which engine"), State::Info,
                                      QStringLiteral("Windows does not say whether a GPU decodes with UVD or VCN. The driver picks the engine.")));

        bool anyDecoding = false;
        QString problem;
        for (const Gpu &gpu : amd) {
            report.rows.push_back(makeRow(tech, QStringLiteral("AMD GPU"), State::Info, describeGpu(gpu)));
            report.rows.push_back(makeRow(tech, QStringLiteral("Direct3D 11 video decode on this GPU"),
                                          decodes(gpu) ? State::Ok : State::Missing, d3dDetail(gpu)));
            if (decodes(gpu))
                anyDecoding = true;
            else
                problem = gpu.opened ? QStringLiteral("Direct3D 11 lists no decode profiles") : gpu.error;
        }
        if (amd.isEmpty())
            report.rows.push_back(makeRow(tech, QStringLiteral("AMD GPU"), State::Info, QStringLiteral("none found")));

        const QString name = QStringLiteral("AMD UVD and VCN");
        if (!d3dStackOk) {
            addVerdict(report, name, State::Missing,
                       QStringLiteral("The FFmpeg or libmpv that came with Spool lacks Direct3D 11 decoding (D3D11VA). Reinstall Spool, and report this if it stays."));
        } else if (amd.isEmpty()) {
            addVerdict(report, name, State::Warning,
                       QStringLiteral("Software stack is ready (FFmpeg D3D11VA, libmpv d3d11va), but this machine has no AMD GPU, so UVD and VCN decode cannot be exercised here."));
        } else if (anyDecoding) {
            QStringList codecs;
            for (const Gpu &gpu : amd) {
                for (const QString &codec : gpu.decode) {
                    if (!codecs.contains(codec))
                        codecs << codec;
                }
            }
            addVerdict(report, name, State::Ok,
                       QStringLiteral("Verified: Direct3D 11 on the AMD GPU lists hardware decode for %1.")
                           .arg(codecs.join(QStringLiteral(", "))));
        } else {
            addVerdict(report, name, State::Missing,
                       QStringLiteral("An AMD GPU is present but Direct3D 11 decode failed: %1. Install or update the AMD Software driver.")
                           .arg(problem));
        }
    }

    av_log_set_level(previousLogLevel);
    return report;
}

} // namespace HwProbe
