#pragma once

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>

// What the video settings dialog keeps between sessions: the mpv options that
// were changed on its Scaling and Color tabs, and free text for any other option.
// MpvWidget gives all of it to mpv when it starts.
struct VideoSettings
{
    // Options whose value differs from mpv's default, by mpv option name.
    // An option that is not here keeps whatever default the installed libmpv has.
    QMap<QString, QString> overrides;

    // The Advanced tab: one "option=value" per line, in the style of mpv.conf.
    QString advanced;

    // One usable line of the Advanced text.
    struct Line
    {
        int number = 0;     // counted from 1 in the text
        QString text;       // the line as written, without surrounding space
        QString option;
        QString value;
        QString problem;    // why Spool does not pass the line on, empty when it does
    };

    // Reads the Advanced text. Empty lines and lines that start with # are skipped.
    // "--option=value", "option=value", and a bare "option" (meaning yes) are
    // accepted, and so is "no-option" for a bare flag. A value may be wrapped in
    // double quotes.
    static QList<Line> parseAdvanced(const QString &text);

    // Why Spool keeps an option to itself, or an empty string for a free one.
    // These are options that Spool sets for its own reasons and that would break
    // the video surface or the menus if they changed behind its back.
    static QString reservedReason(const QString &option);

    // What mpv is given at startup, in order: the overrides, then the Advanced
    // lines, so a line there wins over a choice on the other tabs.
    QList<QPair<QString, QString>> startupOptions() const;

    bool isDefault() const { return overrides.isEmpty() && advanced.trimmed().isEmpty(); }

    // Stored in the application settings.
    static VideoSettings load();
    void save() const;
};
