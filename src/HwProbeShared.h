#pragma once

#include "HwProbe.h"

#include <QMap>
#include <QString>
#include <QStringList>

extern "C" {
#include <libavutil/hwcontext.h>
}

// Pieces of the hardware check that do not depend on the operating system: the
// FFmpeg and libmpv layers, and report building. HwProbe.cpp adds the Linux layers
// (VA-API, DRM nodes) and HwProbeWin.cpp the Windows ones (Direct3D 11, DXGI).
namespace HwProbe::detail {

Row makeRow(const QString &technology, const QString &check, State state, const QString &detail = {});
void addVerdict(Report &report, const QString &technology, State state, const QString &summary);
State fromBool(bool ok);

// Returns whether libmpv accepts hwdec=<value>, or Info when mpv was not asked.
Row mpvRow(const QString &technology, const QMap<QString, bool> &mpv, const QString &value, bool *accepted);

// Whether the shared library loads. A version below zero asks for the plain name,
// which is all Windows uses.
bool libraryLoads(const QString &name, int version = -1);

bool ffmpegHasDeviceType(AVHWDeviceType type);

// Codecs for which some FFmpeg decoder offers hardware acceleration through
// the given device type.
QStringList codecsWithHwConfig(AVHWDeviceType type);

struct OpenResult {
    bool ok = false;
    QString error;
};

OpenResult openDevice(AVHWDeviceType type, const char *device);

} // namespace HwProbe::detail
