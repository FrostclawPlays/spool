#include "VideoSettings.h"

#include <QCoreApplication>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QVariant>

namespace {

const QString kOptionsGroup = QStringLiteral("video/options");
const QString kAdvancedKey = QStringLiteral("video/advanced");

QString translate(const char *text)
{
    return QCoreApplication::translate("VideoSettings", text);
}

// QSettings hands back a value that contains commas as a list when the file was
// edited by hand, so put such a value back together.
QString asText(const QVariant &value)
{
    if (value.metaType().id() == QMetaType::QStringList)
        return value.toStringList().join(QLatin1Char(','));
    return value.toString();
}

bool isPlainOptionName(const QString &name)
{
    if (name.isEmpty())
        return false;
    for (const QChar c : name) {
        if (c.isSpace() || c.unicode() < 0x20 || c == QLatin1Char('/') || c == QLatin1Char('='))
            return false;
    }
    return true;
}

} // namespace

QString VideoSettings::reservedReason(const QString &option)
{
    if (option == QLatin1String("hwdec"))
        return translate("Spool sets this from Playback > Hardware Decoder");

    static const QSet<QString> own = {
        QStringLiteral("vo"),
        QStringLiteral("wid"),
        QStringLiteral("force-window"),
        QStringLiteral("idle"),
        QStringLiteral("keep-open"),
        QStringLiteral("input-default-bindings"),
        QStringLiteral("input-vo-keyboard"),
    };
    if (own.contains(option))
        return translate("Spool needs its own value for this option");
    return {};
}

QList<VideoSettings::Line> VideoSettings::parseAdvanced(const QString &text)
{
    QList<Line> lines;
    const QStringList rows = text.split(QLatin1Char('\n'));
    for (int index = 0; index < rows.size(); ++index) {
        QString row = rows.at(index).trimmed();
        if (row.isEmpty() || row.startsWith(QLatin1Char('#')))
            continue;

        Line line;
        line.number = index + 1;
        line.text = row;
        if (row.startsWith(QLatin1String("--")))
            row.remove(0, 2);

        const qsizetype equals = row.indexOf(QLatin1Char('='));
        if (equals < 0) {
            line.option = row;
            line.value = QStringLiteral("yes");
            if (line.option.startsWith(QLatin1String("no-")) && line.option.size() > 3) {
                line.option.remove(0, 3);
                line.value = QStringLiteral("no");
            }
        } else {
            line.option = row.left(equals).trimmed();
            line.value = row.mid(equals + 1).trimmed();
            if (line.value.size() >= 2 && line.value.startsWith(QLatin1Char('"'))
                && line.value.endsWith(QLatin1Char('"')))
                line.value = line.value.mid(1, line.value.size() - 2);
        }

        if (line.option.isEmpty())
            line.problem = translate("there is no option name before the =");
        else if (!isPlainOptionName(line.option))
            line.problem = translate("write it as option=value");
        else if (line.option.contains(QChar(0)) || line.value.contains(QChar(0)))
            line.problem = translate("the line contains a null character");
        else
            line.problem = reservedReason(line.option);
        lines << line;
    }
    return lines;
}

QList<QPair<QString, QString>> VideoSettings::startupOptions() const
{
    QList<QPair<QString, QString>> options;
    for (auto it = overrides.cbegin(); it != overrides.cend(); ++it)
        options.append(QPair<QString, QString>{it.key(), it.value()});
    for (const Line &line : parseAdvanced(advanced)) {
        if (line.problem.isEmpty())
            options.append(QPair<QString, QString>{line.option, line.value});
    }
    return options;
}

VideoSettings VideoSettings::load()
{
    QSettings settings;
    VideoSettings result;

    settings.beginGroup(kOptionsGroup);
    for (const QString &key : settings.childKeys()) {
        // A hand-edited file could name anything, so keep to what the dialog writes.
        if (!isPlainOptionName(key) || !reservedReason(key).isEmpty())
            continue;
        result.overrides.insert(key, asText(settings.value(key)));
    }
    settings.endGroup();

    result.advanced = asText(settings.value(kAdvancedKey));
    return result;
}

void VideoSettings::save() const
{
    QSettings settings;
    settings.remove(QStringLiteral("video"));
    if (isDefault())
        return;
    for (auto it = overrides.cbegin(); it != overrides.cend(); ++it)
        settings.setValue(kOptionsGroup + QLatin1Char('/') + it.key(), it.value());
    if (!advanced.trimmed().isEmpty())
        settings.setValue(kAdvancedKey, advanced);
}
