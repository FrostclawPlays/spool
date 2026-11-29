#include "VideoSettingsDialog.h"

#include "MpvWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

struct VideoSettingsDialog::Choice
{
    QString value;
    QString label; // shown instead of the value when it is not empty
    QString tip;
};

namespace {

constexpr int kRoleLabel = Qt::UserRole + 1;

// Scaling filters in the order they are listed. libmpv decides which of them it
// has, so a name that this build rejects is left out of the menus.
const char *const kFilters[] = {
    "bilinear", "bicubic_fast", "nearest", "hermite", "mitchell", "catmull_rom", "bicubic",
    "robidoux", "robidouxsharp", "spline16", "spline36", "spline64", "lanczos", "ginseng",
    "sinc", "jinc", "ewa_lanczos", "ewa_lanczossharp", "ewa_lanczos4sharpest", "ewa_lanczossoft",
    "ewa_hanning", "ewa_ginseng", "ewa_robidoux", "ewa_robidouxsharp",
};

bool sameValue(const QString &a, const QString &b)
{
    bool aIsNumber = false;
    bool bIsNumber = false;
    const double x = a.toDouble(&aIsNumber);
    const double y = b.toDouble(&bIsNumber);
    if (aIsNumber && bIsNumber)
        return std::abs(x - y) < 1e-6;
    return a == b;
}

// The "acsp" signature at byte 36 marks an ICC profile, and the header alone is
// 128 bytes long.
bool looksLikeIccProfile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.read(128);
    return header.size() == 128 && header.mid(36, 4) == "acsp";
}

QString expandHome(const QString &path)
{
    if (path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

} // namespace

VideoSettingsDialog::VideoSettingsDialog(MpvWidget *video, QWidget *parent)
    : QDialog(parent)
    , m_video(video)
    , m_settings(VideoSettings::load())
{
    setWindowTitle(tr("Video Settings"));
    setMinimumWidth(520);

    auto *tabs = new QTabWidget(this);
    tabs->addTab(buildScalingTab(), tr("&Scaling"));
    tabs->addTab(buildColorTab(), tr("&Color"));
    tabs->addTab(buildAdvancedTab(), tr("&Advanced"));

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("status"));
    m_status->setWordWrap(true);
    m_status->setMinimumHeight(m_status->fontMetrics().lineSpacing() * 2);
    m_status->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    m_antiringTimer = new QTimer(this);
    m_antiringTimer->setSingleShot(true);
    m_antiringTimer->setInterval(200); // an arrow key held on the spin box changes it many times a second
    connect(m_antiringTimer, &QTimer::timeout, this, [this] {
        if (m_antiring)
            applyOption(QStringLiteral("scale-antiring"), QString::number(m_antiring->value(), 'f', 2));
    });

    markDefaults();
    refresh();
}

bool VideoSettingsDialog::optionExists(const QString &option) const
{
    return !m_video->stringValue(QStringLiteral("option-info/%1/type").arg(option)).isEmpty();
}

QComboBox *VideoSettingsDialog::addChoice(QFormLayout *form, const QString &option, const QString &label,
                                          const QList<Choice> &choices, const QString &tip)
{
    if (!optionExists(option))
        return nullptr;

    QStringList candidates;
    for (const Choice &choice : choices)
        candidates << choice.value;
    const QMap<QString, bool> accepted = MpvWidget::supportedValues(option, candidates);

    auto *combo = new QComboBox(this);
    combo->setObjectName(option);
    for (const Choice &choice : choices) {
        if (!accepted.value(choice.value))
            continue;
        const QString text = choice.label.isEmpty() ? choice.value : choice.label;
        combo->addItem(text, choice.value);
        const int row = combo->count() - 1;
        combo->setItemData(row, text, kRoleLabel);
        if (!choice.tip.isEmpty())
            combo->setItemData(row, choice.tip, Qt::ToolTipRole);
    }
    if (combo->count() == 0) {
        delete combo;
        return nullptr;
    }
    combo->setToolTip(tip);
    connect(combo, &QComboBox::activated, this, [this, option, combo](int index) {
        applyOption(option, combo->itemData(index).toString());
    });
    m_combos.insert(option, combo);
    form->addRow(label, combo);
    return combo;
}

QCheckBox *VideoSettingsDialog::addFlag(QLayout *layout, const QString &option, const QString &label,
                                        const QString &tip)
{
    if (!optionExists(option))
        return nullptr;
    auto *box = new QCheckBox(label, this);
    box->setObjectName(option);
    box->setToolTip(tip);
    connect(box, &QCheckBox::clicked, this, [this, option](bool checked) {
        applyOption(option, checked ? QStringLiteral("yes") : QStringLiteral("no"));
    });
    m_flags.insert(option, box);
    layout->addWidget(box);
    return box;
}

QWidget *VideoSettingsDialog::buildScalingTab()
{
    auto *page = new QWidget(this);
    auto *pageLayout = new QVBoxLayout(page);

    QList<Choice> filters;
    for (const char *name : kFilters) {
        Choice choice{QString::fromLatin1(name), {}, {}};
        const QString n = choice.value;
        if (n == QLatin1String("bilinear"))
            choice.tip = tr("The fastest filter, and the softest.");
        else if (n == QLatin1String("nearest"))
            choice.tip = tr("No interpolation. Each source pixel becomes a visible block.");
        else if (n == QLatin1String("hermite"))
            choice.tip = tr("Smooth, with little ringing.");
        else if (n == QLatin1String("mitchell"))
            choice.tip = tr("A soft cubic filter with little ringing.");
        else if (n == QLatin1String("lanczos"))
            choice.tip = tr("Sharp. It can show ringing around hard edges, which anti-ringing reduces.");
        else if (n.startsWith(QLatin1String("ewa_")))
            choice.tip = tr("An elliptical (polar) filter. Higher quality, and much more work for the GPU.");
        filters << choice;
    }
    QList<Choice> filtersOrSame = filters;
    filtersOrSame.prepend(Choice{QString(), tr("Same as upscaling"), tr("Use the upscaling filter for this too.")});

    auto *filterBox = new QGroupBox(tr("Filters"), page);
    auto *form = new QFormLayout(filterBox);
    addChoice(form, QStringLiteral("scale"), tr("Upscaling:"), filters,
              tr("The filter that enlarges the picture."));
    addChoice(form, QStringLiteral("dscale"), tr("Downscaling:"), filtersOrSame,
              tr("The filter that shrinks the picture, such as 4K on a 1080p screen."));
    addChoice(form, QStringLiteral("cscale"), tr("Chroma upscaling:"), filtersOrSame,
              tr("The filter that enlarges the color planes of subsampled video (4:2:0 and 4:2:2). "
                 "It has no effect on video without subsampling."));

    if (optionExists(QStringLiteral("scale-antiring"))) {
        m_antiring = new QDoubleSpinBox(this);
        m_antiring->setObjectName(QStringLiteral("scale-antiring"));
        m_antiring->setRange(0.0, 1.0);
        m_antiring->setSingleStep(0.05);
        m_antiring->setDecimals(2);
        m_antiring->setSpecialValueText(tr("Off"));
        m_antiring->setToolTip(tr("Reduces ringing around hard edges. It works with sharp filters such as "
                                  "lanczos and spline36, and does not change the ewa_ filters."));
        connect(m_antiring, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!m_refreshing)
                m_antiringTimer->start();
        });
        form->addRow(tr("Anti-ringing:"), m_antiring);
    }
    pageLayout->addWidget(filterBox);

    auto *processBox = new QGroupBox(tr("Processing"), page);
    auto *processLayout = new QVBoxLayout(processBox);
    addFlag(processLayout, QStringLiteral("correct-downscaling"), tr("Correct downscaling"),
            tr("Widens the downscaling filter so that it does not alias when the picture shrinks."));
    addFlag(processLayout, QStringLiteral("linear-downscaling"), tr("Downscale in linear light"),
            tr("Does the downscaling math on linear light, which keeps bright details from darkening."));
    addFlag(processLayout, QStringLiteral("sigmoid-upscaling"), tr("Upscale with a sigmoid curve"),
            tr("Reduces ringing when upscaling with sharp filters."));
    addFlag(processLayout, QStringLiteral("deband"), tr("Remove banding"),
            tr("Smooths the visible steps in gradients such as skies. It costs some GPU time."));
    pageLayout->addWidget(processBox);

    pageLayout->addStretch();

    m_scalingOptions = {QStringLiteral("scale"), QStringLiteral("dscale"), QStringLiteral("cscale"),
                        QStringLiteral("scale-antiring"), QStringLiteral("correct-downscaling"),
                        QStringLiteral("linear-downscaling"), QStringLiteral("sigmoid-upscaling"),
                        QStringLiteral("deband")};
    auto *reset = new QPushButton(tr("Reset Scaling to Defaults"), page);
    reset->setObjectName(QStringLiteral("reset-scaling"));
    connect(reset, &QPushButton::clicked, this, [this] { resetOptions(m_scalingOptions); });
    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(reset);
    pageLayout->addLayout(row);
    return page;
}

QWidget *VideoSettingsDialog::buildColorTab()
{
    auto *page = new QWidget(this);
    auto *pageLayout = new QVBoxLayout(page);

    const auto plain = [](std::initializer_list<const char *> names) {
        QList<Choice> list;
        for (const char *name : names)
            list.append(Choice{QString::fromLatin1(name), {}, {}});
        return list;
    };

    auto *displayBox = new QGroupBox(tr("Display"), page);
    auto *displayForm = new QFormLayout(displayBox);
    addChoice(displayForm, QStringLiteral("target-prim"), tr("Primaries:"),
              plain({"auto", "bt.709", "bt.2020", "display-p3", "dci-p3", "adobe", "prophoto",
                     "bt.601-525", "bt.601-625", "apple", "cie1931", "v-gamut", "s-gamut", "ebu3213",
                     "film-c", "aces-ap0", "aces-ap1", "bt.470m"}),
              tr("The color primaries of the screen that the picture is converted for. "
                 "On auto, mpv assumes the picture's own primaries, or BT.709 without more information."));
    addChoice(displayForm, QStringLiteral("target-trc"), tr("Transfer curve:"),
              plain({"auto", "bt.1886", "srgb", "linear", "gamma1.8", "gamma2.0", "gamma2.2", "gamma2.4",
                     "gamma2.6", "gamma2.8", "prophoto", "pq", "hlg", "v-log", "s-log1", "s-log2", "st428"}),
              tr("The transfer curve (gamma) of the screen that the picture is converted for."));
    addChoice(displayForm, QStringLiteral("target-peak"), tr("Peak brightness:"),
              {{QStringLiteral("auto"), {}, {}}, {QStringLiteral("100"), tr("100 nits"), {}},
               {QStringLiteral("203"), tr("203 nits"), {}}, {QStringLiteral("400"), tr("400 nits"), {}},
               {QStringLiteral("600"), tr("600 nits"), {}}, {QStringLiteral("1000"), tr("1000 nits"), {}},
               {QStringLiteral("4000"), tr("4000 nits"), {}}, {QStringLiteral("10000"), tr("10000 nits"), {}}},
              tr("The brightest level that the screen shows. HDR video is tone mapped to fit it. "
                 "Other values can be set on the Advanced tab."));
    addChoice(displayForm, QStringLiteral("video-output-levels"), tr("Output levels:"),
              {{QStringLiteral("auto"), {}, {}}, {QStringLiteral("limited"), tr("limited"), tr("Studio range, 16 to 235.")},
               {QStringLiteral("full"), tr("full"), tr("Full range, 0 to 255.")}},
              tr("The range of levels that mpv outputs."));
    pageLayout->addWidget(displayBox);

    auto *hdrBox = new QGroupBox(tr("HDR and wide gamut"), page);
    auto *hdrForm = new QFormLayout(hdrBox);
    addChoice(hdrForm, QStringLiteral("tone-mapping"), tr("Tone mapping:"),
              plain({"auto", "clip", "mobius", "reinhard", "hable", "gamma", "linear", "spline", "bt.2390",
                     "bt.2446a", "st2094-40", "st2094-10"}),
              tr("How brightness above the screen's peak is compressed."));
    addChoice(hdrForm, QStringLiteral("hdr-compute-peak"), tr("Detect peak brightness:"),
              plain({"auto", "yes", "no"}),
              tr("Measures each frame's brightest value for better tone mapping. It needs compute shaders."));
    addChoice(hdrForm, QStringLiteral("gamut-mapping-mode"), tr("Gamut mapping:"),
              plain({"auto", "clip", "perceptual", "relative", "saturation", "absolute", "desaturate", "darken",
                     "warn", "linear"}),
              tr("How colors outside the screen's gamut are brought inside it."));
    pageLayout->addWidget(hdrBox);

    auto *iccBox = new QGroupBox(tr("ICC profile"), page);
    auto *iccLayout = new QVBoxLayout(iccBox);
    if (optionExists(QStringLiteral("icc-profile"))) {
        auto *pathRow = new QHBoxLayout;
        m_iccPath = new QLineEdit(this);
        m_iccPath->setObjectName(QStringLiteral("icc-profile"));
        m_iccPath->setPlaceholderText(tr("No profile"));
        m_iccPath->setToolTip(tr("A display profile file (.icc or .icm). The picture is converted to it."));
        auto *browse = new QPushButton(tr("Browse..."), this);
        auto *clear = new QPushButton(tr("Clear"), this);
        browse->setObjectName(QStringLiteral("icc-browse"));
        clear->setObjectName(QStringLiteral("icc-clear"));
        pathRow->addWidget(m_iccPath, 1);
        pathRow->addWidget(browse);
        pathRow->addWidget(clear);
        iccLayout->addLayout(pathRow);
        connect(m_iccPath, &QLineEdit::editingFinished, this, [this] {
            // The line edit also reports editing that ended without a change.
            const QString typed = expandHome(m_iccPath->text().trimmed());
            if (typed != m_video->stringValue(QStringLiteral("icc-profile")))
                applyIccProfile(typed);
        });
        connect(browse, &QPushButton::clicked, this, &VideoSettingsDialog::chooseIccProfile);
        connect(clear, &QPushButton::clicked, this, [this] { applyIccProfile(QString()); });

        auto *form = new QFormLayout;
        addChoice(form, QStringLiteral("icc-intent"), tr("Rendering intent:"),
                  {{QStringLiteral("0"), tr("Perceptual"), {}},
                   {QStringLiteral("1"), tr("Relative colorimetric"), {}},
                   {QStringLiteral("2"), tr("Saturation"), {}},
                   {QStringLiteral("3"), tr("Absolute colorimetric"), {}}},
                  tr("How colors are matched to the profile."));
        iccLayout->addLayout(form);

        auto *note = new QLabel(tr("Spool does not read the display's own profile. Choose a profile file, "
                                   "for example one from your calibration software."), this);
        note->setWordWrap(true);
        iccLayout->addWidget(note);
    }
    pageLayout->addWidget(iccBox);

    pageLayout->addStretch();

    m_colorOptions = {QStringLiteral("target-prim"), QStringLiteral("target-trc"), QStringLiteral("target-peak"),
                      QStringLiteral("video-output-levels"), QStringLiteral("tone-mapping"),
                      QStringLiteral("hdr-compute-peak"), QStringLiteral("gamut-mapping-mode"),
                      QStringLiteral("icc-profile"), QStringLiteral("icc-intent")};
    auto *reset = new QPushButton(tr("Reset Color to Defaults"), page);
    reset->setObjectName(QStringLiteral("reset-color"));
    connect(reset, &QPushButton::clicked, this, [this] { resetOptions(m_colorOptions); });
    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(reset);
    pageLayout->addLayout(row);
    return page;
}

QWidget *VideoSettingsDialog::buildAdvancedTab()
{
    auto *page = new QWidget(this);
    auto *pageLayout = new QVBoxLayout(page);

    auto *intro = new QLabel(
        tr("Any other mpv option, one per line, as in mpv.conf. For example:\n"
           "profile=high-quality\n"
           "interpolation=yes\n"
           "video-sync=display-resample\n"
           "Apply sends the lines to mpv now. Spool also sets them when it starts, after the other tabs, "
           "so a line here wins. Some options only take effect at the next start."),
        this);
    intro->setWordWrap(true);
    pageLayout->addWidget(intro);

    m_advancedText = new QPlainTextEdit(this);
    m_advancedText->setObjectName(QStringLiteral("advanced-text"));
    m_advancedText->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_advancedText->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_advancedText->setPlainText(m_settings.advanced);
    pageLayout->addWidget(m_advancedText, 2);

    m_advancedResult = new QPlainTextEdit(this);
    m_advancedResult->setObjectName(QStringLiteral("advanced-result"));
    m_advancedResult->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_advancedResult->setReadOnly(true);
    m_advancedResult->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_advancedResult->setPlaceholderText(tr("The result of each line appears here."));
    pageLayout->addWidget(m_advancedResult, 1);

    auto *apply = new QPushButton(tr("Apply"), page);
    apply->setObjectName(QStringLiteral("advanced-apply"));
    connect(apply, &QPushButton::clicked, this, &VideoSettingsDialog::applyAdvanced);
    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(apply);
    pageLayout->addLayout(row);

    // The lines that were in effect when Spool started.
    for (const VideoSettings::Line &line : VideoSettings::parseAdvanced(m_settings.advanced)) {
        if (line.problem.isEmpty())
            m_advancedApplied.insert(line.option);
    }
    return page;
}

void VideoSettingsDialog::markDefaults()
{
    for (auto it = m_combos.cbegin(); it != m_combos.cend(); ++it) {
        QComboBox *combo = it.value();
        const QString standard = m_video->defaultValue(it.key());
        for (int row = 0; row < combo->count(); ++row) {
            const QString label = combo->itemData(row, kRoleLabel).toString();
            const bool isDefault = sameValue(combo->itemData(row).toString(), standard);
            combo->setItemText(row, isDefault ? tr("%1 (default)").arg(label) : label);
        }
    }
}

void VideoSettingsDialog::refresh()
{
    m_refreshing = true;

    for (auto it = m_combos.cbegin(); it != m_combos.cend(); ++it) {
        QComboBox *combo = it.value();
        const QString current = m_video->stringValue(it.key());
        int row = -1;
        for (int i = 0; i < combo->count(); ++i) {
            if (sameValue(combo->itemData(i).toString(), current)) {
                row = i;
                break;
            }
        }
        if (row < 0) {
            // A value from the Advanced tab or the environment that the menu does not list.
            const QString text = current.isEmpty() ? tr("(empty)") : current;
            combo->addItem(text, current);
            row = combo->count() - 1;
            combo->setItemData(row, text, kRoleLabel);
        }
        combo->setCurrentIndex(row);
    }

    for (auto it = m_flags.cbegin(); it != m_flags.cend(); ++it)
        it.value()->setChecked(m_video->stringValue(it.key()) == QLatin1String("yes"));

    if (m_antiring)
        m_antiring->setValue(m_video->stringValue(QStringLiteral("scale-antiring")).toDouble());
    if (m_iccPath)
        m_iccPath->setText(m_video->stringValue(QStringLiteral("icc-profile")));

    m_refreshing = false;
}

void VideoSettingsDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refresh();
}

void VideoSettingsDialog::showStatus(const QString &text, bool problem)
{
    m_status->setText(text);
    m_status->setStyleSheet(problem ? QStringLiteral("color: #b00020;") : QString());
}

void VideoSettingsDialog::applyOption(const QString &option, const QString &value)
{
    QString error;
    if (!m_video->setValue(option, value, &error)) {
        showStatus(tr("mpv did not accept %1=%2 (%3).").arg(option, value, error), true);
        refresh(); // show what mpv still has
        return;
    }

    if (sameValue(value, m_video->defaultValue(option)))
        m_settings.overrides.remove(option);
    else
        m_settings.overrides.insert(option, value);
    m_settings.save();

    if (m_advancedApplied.contains(option))
        showStatus(tr("Applied. A line for %1 on the Advanced tab sets it again at the next start.").arg(option));
    else
        showStatus(QString());
}

void VideoSettingsDialog::chooseIccProfile()
{
    const QString start = m_iccPath ? QFileInfo(m_iccPath->text()).absolutePath() : QString();
    const QString path = QFileDialog::getOpenFileName(this, tr("Choose an ICC Profile"), start,
                                                      tr("ICC profiles (*.icc *.icm);;All files (*)"));
    if (!path.isEmpty())
        applyIccProfile(path);
}

void VideoSettingsDialog::applyIccProfile(const QString &path)
{
    if (!path.isEmpty()) {
        const QFileInfo info(path);
        if (!info.isFile() || !info.isReadable()) {
            showStatus(tr("%1 cannot be read.").arg(path), true);
            refresh();
            return;
        }
        if (!looksLikeIccProfile(path)) {
            showStatus(tr("%1 is not an ICC profile.").arg(path), true);
            refresh();
            return;
        }
    }
    applyOption(QStringLiteral("icc-profile"), path);
    refresh();
}

void VideoSettingsDialog::resetOptions(const QStringList &options)
{
    for (const QString &option : options) {
        if (!optionExists(option))
            continue;
        m_video->setValue(option, m_video->defaultValue(option));
        m_settings.overrides.remove(option);
    }
    m_settings.save();
    refresh();
    showStatus(tr("Reset to mpv's defaults."));
}

void VideoSettingsDialog::applyAdvanced()
{
    const QString text = m_advancedText->toPlainText();
    QStringList report;
    QSet<QString> applied;
    bool profileChanged = false;

    for (const VideoSettings::Line &line : VideoSettings::parseAdvanced(text)) {
        const QString what = QStringLiteral("line %1: %2=%3").arg(line.number).arg(line.option, line.value);
        if (!line.problem.isEmpty()) {
            report << tr("line %1: %2 - not used, %3").arg(line.number).arg(line.text, line.problem);
            continue;
        }
        const QString rejection = MpvWidget::validateOption(line.option, line.value);
        if (!rejection.isEmpty()) {
            report << tr("%1 - mpv rejects it (%2)").arg(what, rejection);
            continue;
        }
        QString error;
        if (m_video->setValue(line.option, line.value, &error)) {
            report << tr("%1 - applied").arg(what);
            applied.insert(line.option);
            if (line.option == QLatin1String("profile"))
                profileChanged = true;
        } else {
            report << tr("%1 - saved for the next start, mpv refused it now (%2)").arg(what, error);
            applied.insert(line.option);
        }
    }

    // An option whose line is gone goes back to the choice on the other tabs, or to
    // mpv's default.
    for (const QString &option : std::as_const(m_advancedApplied)) {
        if (applied.contains(option))
            continue;
        if (option == QLatin1String("profile")) {
            report << tr("profile - a removed profile line takes effect at the next start");
            continue;
        }
        const QString restored = m_settings.overrides.contains(option) ? m_settings.overrides.value(option)
                                                                       : m_video->defaultValue(option);
        m_video->setValue(option, restored);
        report << tr("%1 - line removed, back to %2").arg(option, restored.isEmpty() ? tr("(empty)") : restored);
    }
    m_advancedApplied = applied;
    if (profileChanged)
        report << tr("profile - it sets many options, and Spool applies it again on the next start");

    m_settings.advanced = text;
    m_settings.save();
    m_advancedResult->setPlainText(report.join(QLatin1Char('\n')));
    refresh();
    showStatus(QString());
}
