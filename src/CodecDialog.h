#pragma once

#include <QDialog>

// Shows what the installed FFmpeg build can decode and demux, so missing
// codecs are visible instead of surfacing as a vague playback error.
class CodecDialog : public QDialog
{
    Q_OBJECT

public:
    // With showHardwareTab, the dialog opens on the hardware decode check.
    explicit CodecDialog(QWidget *parent = nullptr, bool showHardwareTab = false);
};
