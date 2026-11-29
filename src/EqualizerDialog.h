#pragma once

#include <QDialog>
#include <QString>

#include <array>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

// What the equalizer is set to. It is turned into an FFmpeg filter chain that
// mpv runs on the decoded audio.
struct EqualizerSettings
{
    static constexpr int kBands = 10;
    static constexpr double kMaxGainDb = 12.0;

    bool enabled = false;
    double preampDb = 0.0;                    // applied before the bands
    std::array<double, kBands> gainsDb{};     // one entry per band, all 0 when flat

    static double bandFrequency(int band);    // centre frequency in Hz
    static QString bandLabel(int band);       // "31", "62", ... "1k", ... "16k"

    // True when the preamp and every band are at 0 dB, so the chain would do nothing.
    bool isFlat() const;

    // The filter graph for mpv's lavfi wrapper, or an empty string when the
    // equalizer is off or flat. Bands at or above half the sample rate are left
    // out because FFmpeg rejects them ("Invalid frequency and/or width!").
    // Pass 0 when the sample rate is not known yet to keep every band.
    QString filterGraph(int sampleRate) const;

    // Stored in the application settings, so the choice outlives the session.
    static EqualizerSettings load();
    void save() const;
};

// A window with a preamp and ten band sliders, presets, and an on/off switch.
// It edits a copy of the settings and reports every change.
class EqualizerDialog : public QDialog
{
    Q_OBJECT

public:
    explicit EqualizerDialog(const EqualizerSettings &initial, QWidget *parent = nullptr);

    // Shows new settings without emitting settingsChanged(), for changes that
    // came from somewhere else (the menu switch).
    void setSettings(const EqualizerSettings &settings);

signals:
    void settingsChanged(const EqualizerSettings &settings);

private:
    void refresh();
    void slidersMoved();
    void presetChosen(int index);
    void resetToFlat();
    int matchingPreset() const;

    EqualizerSettings m_settings;
    QCheckBox *m_enable = nullptr;
    QComboBox *m_presets = nullptr;
    QPushButton *m_reset = nullptr;
    QSlider *m_preampSlider = nullptr;
    QLabel *m_preampValue = nullptr;
    std::array<QSlider *, EqualizerSettings::kBands> m_bandSliders{};
    std::array<QLabel *, EqualizerSettings::kBands> m_bandValues{};
};
