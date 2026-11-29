#pragma once

#include <QDialog>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include "VideoSettings.h"

class MpvWidget;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLayout;
class QLineEdit;
class QPlainTextEdit;
class QTimer;

// A window for mpv's scaling and color management options, with a free-form tab
// for any other option. A change takes effect at once and is kept for the next
// start. The controls always show what mpv has, so they stay right when an option
// was set from the Advanced tab or from SPOOL_MPV_OPTIONS.
class VideoSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit VideoSettingsDialog(MpvWidget *video, QWidget *parent = nullptr);

    // Reads every control from mpv again.
    void refresh();

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Choice;

    QWidget *buildScalingTab();
    QWidget *buildColorTab();
    QWidget *buildAdvancedTab();

    bool optionExists(const QString &option) const;
    QComboBox *addChoice(QFormLayout *form, const QString &option, const QString &label,
                         const QList<Choice> &choices, const QString &tip = {});
    QCheckBox *addFlag(QLayout *layout, const QString &option, const QString &label, const QString &tip);
    void markDefaults();

    void applyOption(const QString &option, const QString &value);
    void applyIccProfile(const QString &path);
    void chooseIccProfile();
    void resetOptions(const QStringList &options);
    void applyAdvanced();
    void showStatus(const QString &text, bool problem = false);

    MpvWidget *m_video;
    VideoSettings m_settings;
    bool m_refreshing = false;

    QLabel *m_status = nullptr;
    QMap<QString, QComboBox *> m_combos;
    QMap<QString, QCheckBox *> m_flags;
    QDoubleSpinBox *m_antiring = nullptr;
    QTimer *m_antiringTimer = nullptr; // waits for the spin box to settle
    QLineEdit *m_iccPath = nullptr;
    QStringList m_scalingOptions;
    QStringList m_colorOptions;

    QPlainTextEdit *m_advancedText = nullptr;
    QPlainTextEdit *m_advancedResult = nullptr;
    QSet<QString> m_advancedApplied; // options that the Advanced lines set in the running mpv
};
