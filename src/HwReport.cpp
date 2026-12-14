#include "HwReport.h"

#include "MpvWidget.h"
#include <QtGlobal>

HwProbe::Report runHardwareReport()
{
    // The plain names are what the probe checks. The "-copy" variants share
    // each backend's support, so they need no separate check, except where the
    // probe looks at a copy-back name itself.
#ifdef Q_OS_WIN
    const QStringList backends = {QStringLiteral("nvdec"), QStringLiteral("qsv"), QStringLiteral("d3d11va"),
                                  QStringLiteral("d3d11va-copy")};
#else
    const QStringList backends = {QStringLiteral("nvdec"), QStringLiteral("vaapi"), QStringLiteral("qsv"),
                                  QStringLiteral("vdpau")};
#endif
    return HwProbe::run(MpvWidget::supportedHwdecs(backends));
}
