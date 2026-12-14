#pragma once

#include <QMap>
#include <QString>
#include <QVector>

// Checks whether hardware video decoding can work through each of the four
// engines Spool targets: NVIDIA NVDEC, AMD UVD, AMD VCN, and Intel Quick Sync.
//
// Each engine is checked in layers: the FFmpeg build, the embedded libmpv, the
// driver libraries on this machine, and the GPU hardware actually present.
// The last layer can only pass on a machine that has that hardware.
namespace HwProbe {

enum class State {
    Ok,       // verified on this machine
    Warning,  // the software stack is ready but the hardware cannot be exercised here
    Missing,  // something required is absent or failed
    Info,     // informational
};

struct Row {
    QString technology;
    QString check;
    State state = State::Info;
    QString detail;
};

struct Verdict {
    QString technology;
    State state = State::Info;
    QString summary;
};

struct Report {
    QVector<Verdict> verdicts;
    QVector<Row> rows;
};

// mpvHwdec maps an mpv hwdec value to whether the embedded libmpv accepts it:
// "nvdec", "vaapi", "qsv", and "vdpau" on Linux, "nvdec", "qsv", "d3d11va", and
// "d3d11va-copy" on Windows. Pass an empty map to skip that layer.
Report run(const QMap<QString, bool> &mpvHwdec);

QString stateLabel(State state);

// Plain-text version of the report, used by `spool --hw-report`.
QString toText(const Report &report);

} // namespace HwProbe
