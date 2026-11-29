#include "HwReport.h"

#include "MpvWidget.h"

HwProbe::Report runHardwareReport()
{
    // The plain names are what the probe checks. The "-copy" variants share
    // each backend's support, so they need no separate check.
    const QStringList backends = {QStringLiteral("nvdec"), QStringLiteral("vaapi"), QStringLiteral("qsv"),
                                  QStringLiteral("vdpau")};
    return HwProbe::run(MpvWidget::supportedHwdecs(backends));
}
