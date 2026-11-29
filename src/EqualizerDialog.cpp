#include "EqualizerDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

// Ten bands one octave apart. Each filter is one octave wide, which is the
// usual layout of a graphic equalizer.
constexpr double kBandFrequencies[EqualizerSettings::kBands] = {31, 62, 125, 250, 500,
                                                                 1000, 2000, 4000, 8000, 16000};

// Gains closer to zero than this are left out of the filter chain.
constexpr double kInaudibleGainDb = 0.05;

// Sliders work in tenths of a dB.
constexpr int kSliderUnitsPerDb = 10;

struct Preset
{
    const char *name;
    double preampDb;
    double gainsDb[EqualizerSettings::kBands];
};

// Boosting presets come with a lower preamp by the size of their largest
// boost, so a tone at the top of a boosted band does not clip.
const Preset kPresets[] = {
    {"Flat", 0.0, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {"Bass boost", -6.0, {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}},
    {"Bass reduction", 0.0, {-6, -5, -4, -2, 0, 0, 0, 0, 0, 0}},
    {"Treble boost", -6.0, {0, 0, 0, 0, 0, 0, 2, 4, 5, 6}},
    {"Treble reduction", 0.0, {0, 0, 0, 0, 0, 0, -2, -4, -5, -6}},
    {"Voice", -4.0, {-4, -3, -2, 0, 1, 3, 4, 3, 0, -2}},
    {"Rock", -4.0, {4, 3, 2, 0, -1, -1, 1, 3, 4, 4}},
    {"Pop", -4.0, {-1, 2, 4, 4, 2, 0, -1, -1, -1, -1}},
    {"Classical", 0.0, {0, 0, 0, 0, 0, 0, -3, -3, -3, -4}},
    {"Loudness", -5.0, {5, 3, 0, 0, -1, 0, 0, -1, 3, 5}},
};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

double clampGain(double db)
{
    if (!std::isfinite(db))
        return 0.0;
    const double limited = std::clamp(db, -EqualizerSettings::kMaxGainDb, EqualizerSettings::kMaxGainDb);
    return std::round(limited * kSliderUnitsPerDb) / kSliderUnitsPerDb;
}

// "+3.0", "-4.5", "0.0"
QString formatGain(double db)
{
    const QString digits = QString::number(db, 'f', 1);
    return db > 0.0 ? QStringLiteral("+") + digits : digits;
}

} // namespace

double EqualizerSettings::bandFrequency(int band)
{
    return kBandFrequencies[std::clamp(band, 0, kBands - 1)];
}

QString EqualizerSettings::bandLabel(int band)
{
    const double hz = bandFrequency(band);
    return hz >= 1000.0 ? QStringLiteral("%1k").arg(hz / 1000.0, 0, 'f', 0) : QString::number(hz, 'f', 0);
}

bool EqualizerSettings::isFlat() const
{
    if (std::fabs(preampDb) >= kInaudibleGainDb)
        return false;
    return std::all_of(gainsDb.begin(), gainsDb.end(),
                       [](double gain) { return std::fabs(gain) < kInaudibleGainDb; });
}

QString EqualizerSettings::filterGraph(int sampleRate) const
{
    if (!enabled)
        return {};

    QStringList filters;
    if (std::fabs(preampDb) >= kInaudibleGainDb)
        filters << QStringLiteral("volume=%1dB").arg(QString::number(preampDb, 'f', 1));

    const double nyquist = sampleRate > 0 ? sampleRate / 2.0 : 0.0;
    for (int band = 0; band < kBands; ++band) {
        const double gain = gainsDb[band];
        const double frequency = kBandFrequencies[band];
        if (std::fabs(gain) < kInaudibleGainDb)
            continue;
        if (sampleRate > 0 && frequency >= nyquist)
            continue;
        filters << QStringLiteral("equalizer=f=%1:t=o:w=1:g=%2")
                       .arg(QString::number(frequency, 'f', 0), QString::number(gain, 'f', 1));
    }
    return filters.join(QLatin1Char(','));
}

EqualizerSettings EqualizerSettings::load()
{
    QSettings settings;
    EqualizerSettings result;
    result.enabled = settings.value(QStringLiteral("equalizer/enabled"), false).toBool();
    result.preampDb = clampGain(settings.value(QStringLiteral("equalizer/preamp"), 0.0).toDouble());
    // QSettings returns a value with commas as a list from some files and as one
    // string from others, so take it as a list and split every entry again.
    QStringList gains;
    for (const QString &entry : settings.value(QStringLiteral("equalizer/gains")).toStringList())
        gains << entry.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (int band = 0; band < kBands && band < gains.size(); ++band) {
        bool ok = false;
        const double value = gains[band].toDouble(&ok);
        result.gainsDb[band] = ok ? clampGain(value) : 0.0;
    }
    return result;
}

void EqualizerSettings::save() const
{
    QSettings settings;
    settings.setValue(QStringLiteral("equalizer/enabled"), enabled);
    settings.setValue(QStringLiteral("equalizer/preamp"), preampDb);
    QStringList gains;
    for (const double gain : gainsDb)
        gains << QString::number(gain, 'f', 1);
    settings.setValue(QStringLiteral("equalizer/gains"), gains);
}

EqualizerDialog::EqualizerDialog(const EqualizerSettings &initial, QWidget *parent)
    : QDialog(parent)
    , m_settings(initial)
{
    setWindowTitle(tr("Equalizer"));

    auto *root = new QVBoxLayout(this);

    auto *top = new QHBoxLayout;
    m_enable = new QCheckBox(tr("Enable equalizer"), this);
    m_presets = new QComboBox(this);
    for (const Preset &preset : kPresets)
        m_presets->addItem(tr(preset.name));
    m_presets->addItem(tr("Custom"));
    m_reset = new QPushButton(tr("Reset"), this);
    m_reset->setToolTip(tr("Set the preamp and every band to 0 dB"));
    top->addWidget(m_enable);
    top->addStretch();
    top->addWidget(new QLabel(tr("Preset:"), this));
    top->addWidget(m_presets);
    top->addWidget(m_reset);
    root->addLayout(top);

    // Column 0 is the preamp, column 1 a divider, columns 2 and up the bands.
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    const int valueWidth = QFontMetrics(font()).horizontalAdvance(QStringLiteral("+12.0")) + 6;

    auto makeColumn = [&](int column, const QString &name, QLabel *&valueLabel) {
        valueLabel = new QLabel(this);
        valueLabel->setAlignment(Qt::AlignCenter);
        valueLabel->setMinimumWidth(valueWidth);
        auto *slider = new QSlider(Qt::Vertical, this);
        const int limit = static_cast<int>(EqualizerSettings::kMaxGainDb * kSliderUnitsPerDb);
        slider->setRange(-limit, limit);
        slider->setSingleStep(kSliderUnitsPerDb / 2); // 0.5 dB
        slider->setPageStep(3 * kSliderUnitsPerDb);   // 3 dB
        slider->setTickPosition(QSlider::TicksBothSides);
        slider->setTickInterval(6 * kSliderUnitsPerDb);
        slider->setMinimumHeight(190);
        auto *nameLabel = new QLabel(name, this);
        nameLabel->setAlignment(Qt::AlignCenter);
        grid->addWidget(valueLabel, 0, column, Qt::AlignHCenter);
        grid->addWidget(slider, 1, column, Qt::AlignHCenter);
        grid->addWidget(nameLabel, 2, column, Qt::AlignHCenter);
        connect(slider, &QSlider::valueChanged, this, [this] { slidersMoved(); });
        return slider;
    };

    m_preampSlider = makeColumn(0, tr("Preamp"), m_preampValue);
    m_preampSlider->setToolTip(tr("Raises or lowers the level before the bands. Lower it when you "
                                  "boost bands, so the sound does not clip."));
    auto *divider = new QFrame(this);
    divider->setFrameShape(QFrame::VLine);
    divider->setFrameShadow(QFrame::Sunken);
    grid->addWidget(divider, 0, 1, 3, 1);
    for (int band = 0; band < EqualizerSettings::kBands; ++band) {
        m_bandSliders[band] = makeColumn(2 + band, EqualizerSettings::bandLabel(band) + tr(" Hz"), m_bandValues[band]);
        m_bandSliders[band]->setToolTip(tr("%1 Hz, one octave wide").arg(static_cast<int>(EqualizerSettings::bandFrequency(band))));
    }
    root->addLayout(grid, 1);

    auto *note = new QLabel(tr("Sliders go from -12 to +12 dB. Moving any control turns the equalizer on."), this);
    note->setWordWrap(true);
    root->addWidget(note);

    connect(m_enable, &QCheckBox::toggled, this, [this](bool on) {
        m_settings.enabled = on;
        emit settingsChanged(m_settings);
    });
    connect(m_presets, &QComboBox::activated, this, [this](int index) { presetChosen(index); });
    connect(m_reset, &QPushButton::clicked, this, [this] { resetToFlat(); });

    resize(700, 380);
    refresh();
}

void EqualizerDialog::setSettings(const EqualizerSettings &settings)
{
    m_settings = settings;
    refresh();
}

// Writes m_settings into the controls without triggering their signals.
void EqualizerDialog::refresh()
{
    const QSignalBlocker enableBlocker(m_enable);
    const QSignalBlocker presetBlocker(m_presets);
    m_enable->setChecked(m_settings.enabled);

    const QSignalBlocker preampBlocker(m_preampSlider);
    m_preampSlider->setValue(static_cast<int>(std::lround(m_settings.preampDb * kSliderUnitsPerDb)));
    m_preampValue->setText(formatGain(m_settings.preampDb) + tr(" dB"));

    for (int band = 0; band < EqualizerSettings::kBands; ++band) {
        const QSignalBlocker blocker(m_bandSliders[band]);
        m_bandSliders[band]->setValue(static_cast<int>(std::lround(m_settings.gainsDb[band] * kSliderUnitsPerDb)));
        m_bandValues[band]->setText(formatGain(m_settings.gainsDb[band]));
    }

    const int preset = matchingPreset();
    m_presets->setCurrentIndex(preset >= 0 ? preset : kPresetCount);
}

// A slider was moved by the user.
void EqualizerDialog::slidersMoved()
{
    m_settings.preampDb = clampGain(m_preampSlider->value() / static_cast<double>(kSliderUnitsPerDb));
    for (int band = 0; band < EqualizerSettings::kBands; ++band)
        m_settings.gainsDb[band] = clampGain(m_bandSliders[band]->value() / static_cast<double>(kSliderUnitsPerDb));
    m_settings.enabled = true;
    refresh();
    emit settingsChanged(m_settings);
}

void EqualizerDialog::presetChosen(int index)
{
    if (index < 0 || index >= kPresetCount)
        return; // "Custom" is only a label for the sliders as they are
    const Preset &preset = kPresets[index];
    m_settings.preampDb = preset.preampDb;
    for (int band = 0; band < EqualizerSettings::kBands; ++band)
        m_settings.gainsDb[band] = preset.gainsDb[band];
    m_settings.enabled = true;
    refresh();
    emit settingsChanged(m_settings);
}

void EqualizerDialog::resetToFlat()
{
    m_settings.preampDb = 0.0;
    m_settings.gainsDb.fill(0.0);
    refresh();
    emit settingsChanged(m_settings);
}

// The index of the preset that equals the current sliders, or -1 for none.
int EqualizerDialog::matchingPreset() const
{
    for (int index = 0; index < kPresetCount; ++index) {
        const Preset &preset = kPresets[index];
        bool same = std::fabs(preset.preampDb - m_settings.preampDb) < kInaudibleGainDb;
        for (int band = 0; same && band < EqualizerSettings::kBands; ++band)
            same = std::fabs(preset.gainsDb[band] - m_settings.gainsDb[band]) < kInaudibleGainDb;
        if (same)
            return index;
    }
    return -1;
}
