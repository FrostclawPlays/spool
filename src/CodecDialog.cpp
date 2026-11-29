#include "CodecDialog.h"

#include "FFmpegInfo.h"
#include "HwReport.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QDialogButtonBox>
#include <QSplitter>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QWidget *makeFilteredTable(QWidget *parent, const QStringList &headers,
                           const QVector<QStringList> &rows)
{
    auto *page = new QWidget(parent);
    auto *layout = new QVBoxLayout(page);

    auto *filter = new QLineEdit(page);
    filter->setPlaceholderText(QObject::tr("Filter"));
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);

    auto *model = new QStandardItemModel(page);
    model->setHorizontalHeaderLabels(headers);
    for (const QStringList &row : rows) {
        QList<QStandardItem *> items;
        for (const QString &cell : row) {
            auto *item = new QStandardItem(cell);
            item->setEditable(false);
            items.append(item);
        }
        model->appendRow(items);
    }

    auto *proxy = new QSortFilterProxyModel(page);
    proxy->setSourceModel(model);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy->setFilterKeyColumn(-1);
    QObject::connect(filter, &QLineEdit::textChanged, proxy,
                     &QSortFilterProxyModel::setFilterFixedString);

    auto *view = new QTableView(page);
    view->setModel(proxy);
    view->setSortingEnabled(true);
    view->setAlternatingRowColors(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->verticalHeader()->hide();
    view->horizontalHeader()->setStretchLastSection(true);
    view->resizeColumnsToContents();
    layout->addWidget(view, 1);

    auto *count = new QLabel(page);
    const auto updateCount = [=] {
        count->setText(QObject::tr("%1 of %2 shown").arg(proxy->rowCount()).arg(model->rowCount()));
    };
    updateCount();
    QObject::connect(filter, &QLineEdit::textChanged, page, [=](const QString &) { updateCount(); });
    layout->addWidget(count);

    return page;
}

QWidget *makeOpenFormatsTab(QWidget *parent)
{
    auto *page = new QWidget(parent);
    auto *layout = new QVBoxLayout(page);

    const QVector<FFmpegInfo::OpenFormatCheck> checks = FFmpegInfo::openFormatChecks();
    int present = 0;
    for (const auto &check : checks)
        present += check.present ? 1 : 0;

    auto *intro = new QLabel(
        QObject::tr("Royalty-free and openly specified formats, checked against the FFmpeg "
                    "libraries this build links with. libmpv normally loads the same libraries."),
        page);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *table = new QTableWidget(static_cast<int>(checks.size()), 4, page);
    table->setHorizontalHeaderLabels({QObject::tr("Type"), QObject::tr("Format"),
                                      QObject::tr("Status"), QObject::tr("Provided by")});
    for (int row = 0; row < checks.size(); ++row) {
        const auto &check = checks.at(row);
        auto *type = new QTableWidgetItem(check.family);
        auto *label = new QTableWidgetItem(check.label);
        auto *status = new QTableWidgetItem(check.present ? QObject::tr("Available")
                                                          : QObject::tr("Missing"));
        auto *provider = new QTableWidgetItem(check.providedBy);
        if (!check.present) {
            const QBrush red(QColor(200, 60, 60));
            for (auto *item : {type, label, status, provider})
                item->setForeground(red);
        }
        table->setItem(row, 0, type);
        table->setItem(row, 1, label);
        table->setItem(row, 2, status);
        table->setItem(row, 3, provider);
    }
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->resizeColumnsToContents();
    layout->addWidget(table, 1);

    auto *summary = new QLabel(
        QObject::tr("%1 of %2 present. Patent-encumbered formats such as H.264, H.265, and AAC "
                    "play only if the FFmpeg build includes their decoders; see the Decoders tab.")
            .arg(present)
            .arg(checks.size()),
        page);
    summary->setWordWrap(true);
    layout->addWidget(summary);

    return page;
}

QColor stateColor(HwProbe::State state)
{
    switch (state) {
    case HwProbe::State::Ok: return QColor(46, 139, 87);
    case HwProbe::State::Warning: return QColor(196, 128, 0);
    case HwProbe::State::Missing: return QColor(200, 60, 60);
    case HwProbe::State::Info: break;
    }
    return QColor();
}

void colorState(QTableWidgetItem *item, HwProbe::State state)
{
    const QColor color = stateColor(state);
    if (color.isValid())
        item->setForeground(QBrush(color));
}

QWidget *makeHardwareTab(QWidget *parent)
{
    auto *page = new QWidget(parent);
    auto *layout = new QVBoxLayout(page);

    auto *intro = new QLabel(
        QObject::tr("Checks each hardware video decoder in layers: the FFmpeg build, the embedded libmpv, the "
                    "driver libraries, and the GPU hardware itself. \"Not verified\" means the software is ready "
                    "but this machine has no matching GPU to test. Run \"spool --hw-report\" for the same "
                    "report in a terminal."),
        page);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const HwProbe::Report report = runHardwareReport();
    QApplication::restoreOverrideCursor();

    auto *splitter = new QSplitter(Qt::Vertical, page);

    auto *verdicts = new QTableWidget(static_cast<int>(report.verdicts.size()), 3, splitter);
    verdicts->setHorizontalHeaderLabels({QObject::tr("Decoder"), QObject::tr("Result"), QObject::tr("Summary")});
    for (int row = 0; row < report.verdicts.size(); ++row) {
        const HwProbe::Verdict &verdict = report.verdicts.at(row);
        auto *status = new QTableWidgetItem(HwProbe::stateLabel(verdict.state));
        colorState(status, verdict.state);
        QFont bold = status->font();
        bold.setBold(true);
        status->setFont(bold);
        verdicts->setItem(row, 0, new QTableWidgetItem(verdict.technology));
        verdicts->setItem(row, 1, status);
        verdicts->setItem(row, 2, new QTableWidgetItem(verdict.summary));
    }
    verdicts->setEditTriggers(QAbstractItemView::NoEditTriggers);
    verdicts->setSelectionBehavior(QAbstractItemView::SelectRows);
    verdicts->setWordWrap(true);
    verdicts->verticalHeader()->hide();
    verdicts->horizontalHeader()->setStretchLastSection(true);
    verdicts->resizeColumnsToContents();
    verdicts->setColumnWidth(2, 460);
    verdicts->resizeRowsToContents();

    auto *details = new QTableWidget(static_cast<int>(report.rows.size()), 4, splitter);
    details->setHorizontalHeaderLabels({QObject::tr("Decoder"), QObject::tr("Check"), QObject::tr("Result"),
                                        QObject::tr("Detail")});
    for (int row = 0; row < report.rows.size(); ++row) {
        const HwProbe::Row &entry = report.rows.at(row);
        auto *status = new QTableWidgetItem(HwProbe::stateLabel(entry.state));
        colorState(status, entry.state);
        details->setItem(row, 0, new QTableWidgetItem(entry.technology));
        details->setItem(row, 1, new QTableWidgetItem(entry.check));
        details->setItem(row, 2, status);
        details->setItem(row, 3, new QTableWidgetItem(entry.detail));
    }
    details->setEditTriggers(QAbstractItemView::NoEditTriggers);
    details->setSelectionBehavior(QAbstractItemView::SelectRows);
    details->setAlternatingRowColors(true);
    details->verticalHeader()->hide();
    details->horizontalHeader()->setStretchLastSection(true);
    details->resizeColumnsToContents();

    splitter->addWidget(verdicts);
    splitter->addWidget(details);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);

    return page;
}

QWidget *makeBuildTab(QWidget *parent)
{
    auto *view = new QPlainTextEdit(parent);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::WidgetWidth);

    QString configuration = FFmpegInfo::configuration();
    configuration.replace(QStringLiteral(" --"), QStringLiteral("\n--"));

    view->setPlainText(FFmpegInfo::versionSummary() + QStringLiteral("\n\n")
                       + QObject::tr("License: %1").arg(FFmpegInfo::license())
                       + QStringLiteral("\n\n") + QObject::tr("Configuration:") + QStringLiteral("\n")
                       + configuration);
    return view;
}

} // namespace

CodecDialog::CodecDialog(QWidget *parent, bool showHardwareTab)
    : QDialog(parent)
{
    setWindowTitle(tr("Codec and Format Support"));
    resize(900, 620);

    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    layout->addWidget(tabs, 1);

    tabs->addTab(makeOpenFormatsTab(tabs), tr("Open formats"));
    const int hardwareIndex = tabs->addTab(makeHardwareTab(tabs), tr("Hardware decode"));
    if (showHardwareTab)
        tabs->setCurrentIndex(hardwareIndex);

    QVector<QStringList> decoderRows;
    for (const auto &row : FFmpegInfo::decoders())
        decoderRows.append(QStringList{row.name, row.type, row.codec, row.description});
    tabs->addTab(makeFilteredTable(tabs, {tr("Decoder"), tr("Type"), tr("Codec"), tr("Description")},
                                   decoderRows),
                 tr("Decoders (%1)").arg(decoderRows.size()));

    QVector<QStringList> demuxerRows;
    for (const auto &row : FFmpegInfo::demuxers())
        demuxerRows.append(QStringList{row.name, row.description, row.extensions});
    tabs->addTab(makeFilteredTable(tabs, {tr("Demuxer"), tr("Description"), tr("Extensions")},
                                   demuxerRows),
                 tr("Containers (%1)").arg(demuxerRows.size()));

    QVector<QStringList> protocolRows;
    for (const QString &name : FFmpegInfo::protocols())
        protocolRows.append(QStringList{name});
    tabs->addTab(makeFilteredTable(tabs, {tr("Protocol")}, protocolRows),
                 tr("Protocols (%1)").arg(protocolRows.size()));

    tabs->addTab(makeBuildTab(tabs), tr("Build"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}
