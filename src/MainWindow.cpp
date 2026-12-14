#include "MainWindow.h"

#include "CodecDialog.h"
#include "FFmpegInfo.h"
#include "IdleInhibitor.h"
#include "WaylandBridge.h"
#ifdef Q_OS_WIN
#include "MediaKeys.h"
#else
#include "MprisService.h"
#endif
#include "MpvWidget.h"
#include "PlaylistFile.h"
#include "PlaylistMoves.h"
#include "PlaylistView.h"
#include "SeekSlider.h"
#include "VideoSettingsDialog.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QShowEvent>
#include <QItemSelectionModel>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef SPOOL_VERSION
#define SPOOL_VERSION "dev"
#endif

namespace {

// The Chapters menu lists this many chapters at most, so it stays one column on
// a laptop screen. Longer lists stay usable in the chapter list panel, which scrolls.
constexpr int kMaxChapterMenuEntries = 25;

// Pressing Previous within this many seconds of a chapter's start goes to the
// chapter before it. Later than that, it restarts the current chapter.
constexpr double kRestartChapterAfter = 3.0;

// Chapters that start at the very beginning get no tick mark on the seek bar.
constexpr double kMinChapterMarkTime = 0.5;

// mpv reports chapter times relative to the first timestamp in the file, which
// is often a few milliseconds off the authored value (11.993 for a chapter set
// at 12 s). Whole seconds are shown rounded down, so without a small allowance
// that chapter would be listed as 0:11.
constexpr double kChapterDisplayTolerance = 0.1;

// A loop shorter than this would make mpv seek back several times a second.
constexpr double kMinLoopLength = 0.1;

// File names built from a title are cut to this many characters.
constexpr int kMaxScreenshotNameLength = 60;

// Audio and subtitle delays move in steps of this many seconds from the keyboard.
constexpr double kDelayStep = 0.1;

// The largest delays Spool sets. A subtitle file cut for another edition of a
// film can be minutes out; audio that far out is not a sync problem. mpv buffers
// delayed audio, so that limit is kept small.
constexpr double kMaxAudioDelay = 10.0;
constexpr double kMaxSubtitleDelay = 3600.0;

// Delays are kept to whole milliseconds, so anything below half of one is zero.
bool isDelaySet(double seconds)
{
    return std::fabs(seconds) >= 0.0005;
}

QKeySequence ks(const char *text)
{
    return QKeySequence(QString::fromLatin1(text));
}

// Icon themes exist on most Linux desktops and nowhere else. Where the theme has
// no icon of the name, Qt's own media icons stand in, which is the case on Windows.
QIcon themeOrStyleIcon(const char *themeName)
{
    QIcon icon = QIcon::fromTheme(QString::fromLatin1(themeName));
    if (!icon.isNull())
        return icon;

    struct Entry {
        const char *name;
        QStyle::StandardPixmap pixmap;
    };
    static const Entry entries[] = {
        {"media-playback-start", QStyle::SP_MediaPlay},
        {"media-playback-pause", QStyle::SP_MediaPause},
        {"media-playback-stop", QStyle::SP_MediaStop},
        {"media-skip-forward", QStyle::SP_MediaSkipForward},
        {"media-skip-backward", QStyle::SP_MediaSkipBackward},
        {"audio-volume-high", QStyle::SP_MediaVolume},
        {"audio-volume-muted", QStyle::SP_MediaVolumeMuted},
    };
    for (const Entry &entry : entries) {
        if (std::strcmp(entry.name, themeName) == 0)
            return QApplication::style()->standardIcon(entry.pixmap);
    }
    return {};
}

void applyIcon(QToolButton *button, const char *themeName, const QString &fallbackText)
{
    const QIcon icon = themeOrStyleIcon(themeName);
    if (icon.isNull()) {
        button->setIcon(QIcon());
        button->setText(fallbackText);
    } else {
        button->setText(QString());
        button->setIcon(icon);
    }
}

QToolButton *makeButton(QWidget *parent, const char *themeName, const QString &fallbackText,
                        const QString &tooltip)
{
    auto *button = new QToolButton(parent);
    applyIcon(button, themeName, fallbackText);
    button->setToolTip(tooltip);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

QString formatTime(double seconds)
{
    if (!(seconds > 0.0))
        seconds = 0.0;
    const qint64 total = static_cast<qint64>(seconds);
    const int hours = static_cast<int>(total / 3600);
    const int minutes = static_cast<int>((total / 60) % 60);
    const int secs = static_cast<int>(total % 60);
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(secs, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(secs, 2, 10, QLatin1Char('0'));
}

QString formatChapterTime(double seconds)
{
    return formatTime(seconds + kChapterDisplayTolerance);
}

// Like formatTime() with one decimal, for loop points where tenths matter.
QString formatPreciseTime(double seconds)
{
    if (!(seconds > 0.0))
        seconds = 0.0;
    const qint64 tenths = static_cast<qint64>(seconds * 10.0 + 1e-6);
    return QStringLiteral("%1.%2").arg(formatTime(seconds)).arg(tenths % 10);
}

// "+0.2 s", "-1.25 s", "0 s": at most three decimals, at least one.
QString formatDelay(double seconds)
{
    const qint64 milliseconds = std::llround(seconds * 1000.0);
    if (milliseconds == 0)
        return QStringLiteral("0 s");
    QString digits = QString::number(std::abs(milliseconds) / 1000.0, 'f', 3);
    while (digits.endsWith(QLatin1Char('0')) && !digits.endsWith(QStringLiteral(".0")))
        digits.chop(1);
    return (milliseconds < 0 ? QStringLiteral("-") : QStringLiteral("+")) + digits + QStringLiteral(" s");
}

// A piece of text that is safe to use in a file name on any file system:
// letters and digits of any script stay, spaces become "_", and every other
// character, including "/", is dropped.
QString fileNamePart(const QString &text)
{
    QString result;
    for (const QChar c : text) {
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('.'))
            result += c;
        else if (c.isSpace() || c == QLatin1Char('_'))
            result += QLatin1Char('_');
    }
    // A leading dot would hide the file, and ".." has to stay out entirely.
    while (result.startsWith(QLatin1Char('.')) || result.startsWith(QLatin1Char('_')))
        result.remove(0, 1);
    result = result.left(kMaxScreenshotNameLength);
    while (result.endsWith(QLatin1Char('_')) || result.endsWith(QLatin1Char('.')))
        result.chop(1);
    return result;
}

// Converts a path, file:// URL, or other URL into the string mpv should load.
QString toTarget(const QString &input)
{
    const QString text = input.trimmed();
    if (text.isEmpty())
        return {};
    if (text.contains(QStringLiteral("://"))) {
        const QUrl url(text);
        return url.isLocalFile() ? url.toLocalFile() : text;
    }
    return QFileInfo(text).absoluteFilePath();
}

// Built from every container FFmpeg can demux, so the file dialog does not
// hide formats that a hand-written extension list would forget.
QString mediaFilter()
{
    static const QString filter = [] {
        QStringList globs;
        for (const QString &extension : FFmpegInfo::mediaExtensions())
            globs << QStringLiteral("*.") + extension;
        return QObject::tr("Media files (%1);;All files (*)").arg(globs.join(QLatin1Char(' ')));
    }();
    return filter;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Spool"));
    setAcceptDrops(true);
    resize(1100, 680);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(2500);
    connect(m_hideTimer, &QTimer::timeout, this, &MainWindow::hideControlsIfIdle);

    m_trackTimer = new QTimer(this);
    m_trackTimer->setSingleShot(true);
    m_trackTimer->setInterval(0);
    connect(m_trackTimer, &QTimer::timeout, this, [this] {
        rebuildTrackMenus();
        updateInhibition(); // the tracks say whether there is moving video
    });

    m_chapterTimer = new QTimer(this);
    m_chapterTimer->setSingleShot(true);
    m_chapterTimer->setInterval(0);
    connect(m_chapterTimer, &QTimer::timeout, this, &MainWindow::rebuildChapters);

    m_equalizerTimer = new QTimer(this);
    m_equalizerTimer->setSingleShot(true);
    m_equalizerTimer->setInterval(80); // a dragged slider changes many times a second
    connect(m_equalizerTimer, &QTimer::timeout, this, &MainWindow::applyEqualizer);

    // A position is also written now and then while a file plays, so a crash or a
    // kill loses at most this much.
    m_resumeTimer = new QTimer(this);
    m_resumeTimer->setInterval(30000);
    connect(m_resumeTimer, &QTimer::timeout, this, [this] {
        if (!m_paused)
            rememberPosition();
    });
    m_resumeTimer->start();

    buildUi();
    buildMenus();
    connectPlayer();

    QSettings settings;
    restoreGeometry(settings.value(QStringLiteral("window/geometry")).toByteArray());
    m_lastDir = settings.value(QStringLiteral("paths/lastDir"), QDir::homePath()).toString();
    m_hwdecMode = settings.value(QStringLiteral("playback/hwdecMode"), QStringLiteral("auto-safe")).toString();
    selectHwdecAction();
    applyHwdec();
    // A hand-edited value outside mpv's range (volume-max is 130) would be refused.
    m_video->setValue(QStringLiteral("volume"),
                      QString::number(std::clamp(settings.value(QStringLiteral("playback/volume"), 100).toInt(), 0, 130)));

    setKeepAwake(settings.value(QStringLiteral("playback/keepAwake"), true).toBool());
    setResumeEnabled(settings.value(QStringLiteral("playback/resume"), true).toBool());

    m_equalizer = EqualizerSettings::load();
    m_equalizerToggleAction->setChecked(m_equalizer.enabled);
    applyEqualizer();

    rebuildTrackMenus();
    rebuildChapters();
    updateLoopState();
    updatePlayButton();
    statusBar()->showMessage(
        tr("Open a file with Ctrl+O, drop files here, or open a URL with Ctrl+U."));
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_video = new MpvWidget(central);
    m_video->setMinimumSize(320, 180);
    // Clicking the video takes keyboard focus back from the playlist or chapter
    // list, which keep Up and Down for themselves while they have it.
    m_video->setFocusPolicy(Qt::ClickFocus);
    layout->addWidget(m_video, 1);

    m_controls = new QWidget(central);
    auto *controlsLayout = new QVBoxLayout(m_controls);
    controlsLayout->setContentsMargins(10, 6, 10, 8);
    controlsLayout->setSpacing(4);

    auto *seekRow = new QHBoxLayout;
    m_timeLabel = new QLabel(QStringLiteral("0:00"), m_controls);
    m_durationLabel = new QLabel(QStringLiteral("0:00"), m_controls);
    m_seek = new SeekSlider(Qt::Horizontal, m_controls);
    m_seek->setRange(0, 0);
    m_seek->setFocusPolicy(Qt::NoFocus);
    seekRow->addWidget(m_timeLabel);
    seekRow->addWidget(m_seek, 1);
    seekRow->addWidget(m_durationLabel);
    controlsLayout->addLayout(seekRow);

    auto *buttonRow = new QHBoxLayout;
    m_prevButton = makeButton(m_controls, "media-skip-backward", tr("Prev"), tr("Previous"));
    m_playButton = makeButton(m_controls, "media-playback-start", tr("Play"), tr("Play or pause"));
    m_stopButton = makeButton(m_controls, "media-playback-stop", tr("Stop"), tr("Stop"));
    m_nextButton = makeButton(m_controls, "media-skip-forward", tr("Next"), tr("Next"));
    m_muteButton = makeButton(m_controls, "audio-volume-high", tr("Mute"), tr("Mute"));
    m_muteButton->setCheckable(true);

    m_volume = new QSlider(Qt::Horizontal, m_controls);
    m_volume->setRange(0, 130);
    m_volume->setValue(100);
    m_volume->setFixedWidth(120);
    m_volume->setFocusPolicy(Qt::NoFocus);
    m_volume->setToolTip(tr("Volume"));

    buttonRow->addWidget(m_prevButton);
    buttonRow->addWidget(m_playButton);
    buttonRow->addWidget(m_stopButton);
    buttonRow->addWidget(m_nextButton);
    buttonRow->addStretch(1);
    buttonRow->addWidget(m_muteButton);
    buttonRow->addWidget(m_volume);
    controlsLayout->addLayout(buttonRow);

    layout->addWidget(m_controls);
    setCentralWidget(central);

    connect(m_prevButton, &QToolButton::clicked, this, [this] { m_video->command({"playlist-prev"}); });
    connect(m_nextButton, &QToolButton::clicked, this, [this] { m_video->command({"playlist-next"}); });
    connect(m_playButton, &QToolButton::clicked, this, [this] { m_video->command({"cycle", "pause"}); });
    connect(m_stopButton, &QToolButton::clicked, this, [this] { m_video->command({"stop"}); });
    connect(m_muteButton, &QToolButton::clicked, this, [this] { m_video->command({"cycle", "mute"}); });
    connect(m_volume, &QSlider::valueChanged, this, [this](int value) {
        m_video->setValue(QStringLiteral("volume"), QString::number(value));
    });

    connect(m_seek, &QSlider::sliderMoved, this, [this](int milliseconds) {
        m_timeLabel->setText(formatTime(milliseconds / 1000.0));
        m_video->command({"seek", QString::number(milliseconds / 1000.0, 'f', 3), "absolute+keyframes"});
    });
    connect(m_seek, &QSlider::sliderReleased, this, [this] {
        m_video->command({"seek", QString::number(m_seek->value() / 1000.0, 'f', 3), "absolute+exact"});
    });

    m_playlistDock = new QDockWidget(tr("Playlist"), this);
    m_playlistDock->setObjectName(QStringLiteral("playlistDock"));
    m_playlist = new PlaylistView(m_playlistDock);
    m_playlist->setFocusPolicy(Qt::ClickFocus);
    m_playlist->setAlternatingRowColors(true);
    m_playlistDock->setWidget(m_playlist);
    addDockWidget(Qt::RightDockWidgetArea, m_playlistDock);
    m_playlistDock->hide();

    connect(m_playlist, &QListWidget::itemActivated, this, [this](QListWidgetItem *) {
        const int row = m_playlist->currentRow();
        if (row >= 0)
            m_video->setValue(QStringLiteral("playlist-pos"), QString::number(row));
    });
    // Delete removes the selected rows, or the current one when none is selected.
    // Alt+Up and Alt+Down move the selected rows by one place.
    const auto playlistShortcut = [this](const QKeySequence &keys, const std::function<void()> &handler) {
        auto *shortcut = new QShortcut(keys, m_playlist);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, [handler] { handler(); });
    };
    playlistShortcut(QKeySequence(Qt::Key_Delete), [this] {
        QList<int> rows = m_playlist->selectedRows();
        if (rows.isEmpty() && m_playlist->currentRow() >= 0)
            rows << m_playlist->currentRow();
        removePlaylistRows(rows);
    });
    playlistShortcut(QKeySequence(Qt::ALT | Qt::Key_Up), [this] { moveSelectedRows(-1); });
    playlistShortcut(QKeySequence(Qt::ALT | Qt::Key_Down), [this] { moveSelectedRows(1); });

    connect(m_playlist, &PlaylistView::rowsMoved, this, &MainWindow::movePlaylistRows);
    connect(m_playlist, &PlaylistView::targetsDropped, this, &MainWindow::insertAtSlot);
    m_playlist->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_playlist, &QWidget::customContextMenuRequested, this, &MainWindow::showPlaylistMenu);

    m_chapterDock = new QDockWidget(tr("Chapters"), this);
    m_chapterDock->setObjectName(QStringLiteral("chapterDock"));
    m_chapterList = new QTreeWidget(m_chapterDock);
    m_chapterList->setColumnCount(2);
    m_chapterList->setHeaderHidden(true);
    m_chapterList->setRootIsDecorated(false);
    m_chapterList->setUniformRowHeights(true);
    m_chapterList->setAlternatingRowColors(true);
    m_chapterList->setFocusPolicy(Qt::ClickFocus);
    m_chapterList->header()->setStretchLastSection(true);
    m_chapterDock->setWidget(m_chapterList);
    addDockWidget(Qt::RightDockWidgetArea, m_chapterDock);
    tabifyDockWidget(m_playlistDock, m_chapterDock);
    m_chapterDock->hide();

    connect(m_chapterList, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        goToChapter(m_chapterList->indexOfTopLevelItem(item));
    });

    // Both lists show items the user moves through with Up and Down, keys that
    // are also the volume shortcuts. See eventFilter().
    m_playlist->installEventFilter(this);
    m_chapterList->installEventFilter(this);

    m_loopLabel = new QLabel(this);
    m_loopLabel->setContentsMargins(0, 0, 16, 0);
    m_loopLabel->hide();
    statusBar()->addPermanentWidget(m_loopLabel);
    m_chapterLabel = new QLabel(this);
    m_chapterLabel->setContentsMargins(0, 0, 16, 0);
    m_chapterLabel->hide();
    statusBar()->addPermanentWidget(m_chapterLabel);
    m_delayLabel = new QLabel(this);
    m_delayLabel->setContentsMargins(0, 0, 16, 0);
    m_delayLabel->hide();
    statusBar()->addPermanentWidget(m_delayLabel);
    m_infoLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_infoLabel);
}

QAction *MainWindow::createAction(QMenu *menu, const QString &text,
                                  const QList<QKeySequence> &shortcuts,
                                  const std::function<void()> &handler)
{
    auto *action = new QAction(text, this);
    if (!shortcuts.isEmpty())
        action->setShortcuts(shortcuts);
    connect(action, &QAction::triggered, this, [handler] { handler(); });
    menu->addAction(action);
    // Also register on the window so shortcuts keep working while the menu bar is hidden.
    addAction(action);
    return action;
}

void MainWindow::buildMenus()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
    createAction(fileMenu, tr("&Open Files..."), {ks("Ctrl+O")}, [this] { openFiles(); });
    createAction(fileMenu, tr("Open &Folder..."), {}, [this] { openFolder(); });
    createAction(fileMenu, tr("Open &URL..."), {ks("Ctrl+U")}, [this] { openUrl(); });
    createAction(fileMenu, tr("&Add to Playlist..."), {ks("Ctrl+Shift+O")}, [this] { addFiles(); });
    fileMenu->addSeparator();
    // Saved playlists are M3U8 files. The list of the ones in Spool's own folder is
    // built when the menu opens.
    m_playlistsMenu = fileMenu->addMenu(tr("&Playlists"));
    createAction(m_playlistsMenu, tr("&Save Playlist As..."), {}, [this] { savePlaylist(); });
    createAction(m_playlistsMenu, tr("&Open Playlist File..."), {}, [this] { chooseAndOpenPlaylist(false); });
    createAction(m_playlistsMenu, tr("&Add Playlist File to Playlist..."), {},
                 [this] { chooseAndOpenPlaylist(true); });
    m_playlistsMenu->addSeparator();
    m_playlistFolderAction = createAction(m_playlistsMenu, tr("Open Playlists &Folder"), {},
                                          [this] { openPlaylistFolder(); });
    connect(m_playlistsMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildSavedPlaylistsMenu);
    fileMenu->addSeparator();
    createAction(fileMenu, tr("&Quit"), {ks("Ctrl+Q")}, [this] { close(); });

    QMenu *playbackMenu = menuBar()->addMenu(tr("&Playback"));
    m_playPauseAction = createAction(playbackMenu, tr("&Play"), {ks("Space")},
                                     [this] { m_video->command({"cycle", "pause"}); });
    createAction(playbackMenu, tr("&Stop"), {ks("S")}, [this] { m_video->command({"stop"}); });
    createAction(playbackMenu, tr("Pre&vious"), {ks("Ctrl+Left")},
                 [this] { m_video->command({"playlist-prev"}); });
    createAction(playbackMenu, tr("&Next"), {ks("Ctrl+Right")},
                 [this] { m_video->command({"playlist-next"}); });

    // Repeat maps to mpv's loop-file and loop-playlist, which MPRIS clients also set
    // (its LoopStatus), so the menu follows whichever side changed it.
    QMenu *repeatMenu = playbackMenu->addMenu(tr("&Repeat"));
    m_repeatGroup = new QActionGroup(this);
    const auto addRepeat = [this, repeatMenu](const QString &text, const QString &loopFile,
                                              const QString &loopPlaylist) {
        QAction *action = repeatMenu->addAction(text);
        action->setCheckable(true);
        m_repeatGroup->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, loopFile, loopPlaylist] { setRepeat(loopFile, loopPlaylist); });
        return action;
    };
    m_repeatOffAction = addRepeat(tr("&Off"), QStringLiteral("no"), QStringLiteral("no"));
    m_repeatFileAction = addRepeat(tr("Repeat &File"), QStringLiteral("inf"), QStringLiteral("no"));
    m_repeatPlaylistAction = addRepeat(tr("Repeat &Playlist"), QStringLiteral("no"), QStringLiteral("inf"));
    m_repeatOffAction->setChecked(true);

    // Shuffle puts the playlist in random order, with the current entry first. MPRIS
    // clients set it too (its Shuffle property), so the menu follows both.
    m_shuffleAction = createAction(playbackMenu, tr("&Shuffle"), {ks("Ctrl+H")},
                                   [this] { setShuffle(m_shuffleAction->isChecked()); });
    m_shuffleAction->setCheckable(true);

    // While a video plays, the desktop is asked not to start the screen saver, blank
    // the screen, or lock it. See IdleInhibitor.
    m_keepAwakeAction = createAction(playbackMenu, tr("Keep Screen &Awake During Video"), {},
                                     [this] { setKeepAwake(m_keepAwakeAction->isChecked()); });
    m_keepAwakeAction->setCheckable(true);
    m_keepAwakeAction->setChecked(true);

    // Opening a file again carries on where it stopped. See ResumeStore.
    m_resumeAction = createAction(playbackMenu, tr("Resu&me Where You Left Off"), {},
                                  [this] { setResumeEnabled(m_resumeAction->isChecked()); });
    m_resumeAction->setCheckable(true);
    m_resumeAction->setChecked(true);
    createAction(playbackMenu, tr("Forget Saved Pos&itions..."), {}, [this] { forgetSavedPositions(); });

    // Media keys. A Linux desktop that handles them itself sends them to the player
    // over MPRIS and the window never sees them. These are for desktops that pass the
    // keys on to the focused window. On Windows they cover the keys while the window
    // has the focus; MediaKeys takes them for the whole session while a file is open.
    const auto mediaKey = [this](Qt::Key key, const std::function<void()> &handler) {
        auto *action = new QAction(this);
        action->setShortcut(QKeySequence(key));
        action->setShortcutContext(Qt::ApplicationShortcut);
        connect(action, &QAction::triggered, this, [handler] { handler(); });
        addAction(action);
    };
    mediaKey(Qt::Key_MediaTogglePlayPause, [this] { m_video->command({"cycle", "pause"}); });
    mediaKey(Qt::Key_MediaPlay, [this] { m_video->setValue(QStringLiteral("pause"), QStringLiteral("no")); });
    mediaKey(Qt::Key_MediaPause, [this] { m_video->setValue(QStringLiteral("pause"), QStringLiteral("yes")); });
    mediaKey(Qt::Key_MediaStop, [this] { m_video->command({"stop"}); });
    mediaKey(Qt::Key_MediaNext, [this] { m_video->command({"playlist-next"}); });
    mediaKey(Qt::Key_MediaPrevious, [this] { m_video->command({"playlist-prev"}); });
    playbackMenu->addSeparator();
    createAction(playbackMenu, tr("Back 5 s"), {ks("Left")},
                 [this] { m_video->command({"seek", "-5", "relative"}); });
    createAction(playbackMenu, tr("Forward 5 s"), {ks("Right")},
                 [this] { m_video->command({"seek", "5", "relative"}); });
    createAction(playbackMenu, tr("Back 30 s"), {ks("Shift+Left")},
                 [this] { m_video->command({"seek", "-30", "relative"}); });
    createAction(playbackMenu, tr("Forward 30 s"), {ks("Shift+Right")},
                 [this] { m_video->command({"seek", "30", "relative"}); });
    createAction(playbackMenu, tr("Restart from &Beginning"), {ks("Ctrl+Home")},
                 [this] { restartFromBeginning(); });
    playbackMenu->addSeparator();
    // mpv pauses playback after a frame step, so stepping from a playing video
    // also freezes it on that frame.
    createAction(playbackMenu, tr("Next &Frame"), {QKeySequence(Qt::Key_Period)},
                 [this] { m_video->command({"frame-step"}); });
    createAction(playbackMenu, tr("Previous F&rame"), {QKeySequence(Qt::Key_Comma)},
                 [this] { m_video->command({"frame-back-step"}); });
    playbackMenu->addSeparator();
    m_loopAction = createAction(playbackMenu, QString(), {ks("L")}, [this] { cycleLoop(); });
    m_clearLoopAction = createAction(playbackMenu, tr("Cancel A-B Loop"), {ks("Shift+L")},
                                     [this] { clearLoop(); });
    playbackMenu->addSeparator();
    createAction(playbackMenu, tr("Take &Screenshot"), {ks("Ctrl+S")},
                 [this] { takeScreenshot(true); });
    createAction(playbackMenu, tr("Take Screenshot Without Subtitles"), {ks("Ctrl+Shift+S")},
                 [this] { takeScreenshot(false); });
    createAction(playbackMenu, tr("Open Screenshot &Folder"), {}, [this] { openScreenshotFolder(); });
    playbackMenu->addSeparator();

    QMenu *speedMenu = playbackMenu->addMenu(tr("S&peed"));
    for (const double speed : {0.5, 0.75, 1.0, 1.25, 1.5, 2.0}) {
        createAction(speedMenu, QStringLiteral("%1x").arg(speed), {}, [this, speed] { setSpeed(speed); });
    }
    createAction(playbackMenu, tr("Slower"), {ks("[")}, [this] { setSpeed(m_speed - 0.25); });
    createAction(playbackMenu, tr("Faster"), {ks("]")}, [this] { setSpeed(m_speed + 0.25); });
    createAction(playbackMenu, tr("Normal Speed"), {ks("Backspace")}, [this] { setSpeed(1.0); });
    playbackMenu->addSeparator();
    createAction(playbackMenu, tr("Cycle Audio Track"), {ks("A")},
                 [this] { m_video->command({"cycle", "aid"}); });
    createAction(playbackMenu, tr("Cycle Subtitle Track"), {ks("J")},
                 [this] { m_video->command({"cycle", "sid"}); });
    playbackMenu->addSeparator();
    QMenu *hwdecMenu = playbackMenu->addMenu(tr("Hardware &Decoder"));
    m_hwdecGroup = new QActionGroup(this);
    m_hwdecGroup->setExclusive(true);
    struct HwdecChoice {
        const char *label;
        const char *value;
    };
#ifdef Q_OS_WIN
    static const HwdecChoice hwdecChoices[] = {
        {"Automatic (safe)", "auto-safe"},
        {"NVIDIA NVDEC", "nvdec"},
        {"NVIDIA NVDEC (copy-back)", "nvdec-copy"},
        {"Direct3D 11 (AMD UVD and VCN, Intel, NVIDIA)", "d3d11va"},
        {"Direct3D 11 (copy-back)", "d3d11va-copy"},
        {"DXVA2", "dxva2"},
        {"DXVA2 (copy-back)", "dxva2-copy"},
        {"Intel Quick Sync (QSV)", "qsv"},
        {"Intel Quick Sync (copy-back)", "qsv-copy"},
        {"Off (software decoding)", "no"},
    };
#else
    static const HwdecChoice hwdecChoices[] = {
        {"Automatic (safe)", "auto-safe"},
        {"NVIDIA NVDEC", "nvdec"},
        {"NVIDIA NVDEC (copy-back)", "nvdec-copy"},
        {"VA-API (AMD UVD and VCN, Intel)", "vaapi"},
        {"VA-API (copy-back)", "vaapi-copy"},
        {"Intel Quick Sync (QSV)", "qsv"},
        {"Intel Quick Sync (copy-back)", "qsv-copy"},
        {"VDPAU", "vdpau"},
        {"Off (software decoding)", "no"},
    };
#endif
    for (const HwdecChoice &choice : hwdecChoices) {
        const QString value = QString::fromLatin1(choice.value);
        QAction *action = hwdecMenu->addAction(QString::fromUtf8(choice.label));
        action->setCheckable(true);
        action->setData(value);
        m_hwdecGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, value] {
            m_hwdecMode = value;
            applyHwdec();
        });
    }
    hwdecMenu->addSeparator();
    QAction *hwCheck = hwdecMenu->addAction(tr("Check Hardware Support..."));
    connect(hwCheck, &QAction::triggered, this, [this] { showCodecDialog(true); });
    createAction(playbackMenu, tr("&Video Settings..."), {ks("Ctrl+,")}, [this] { showVideoSettings(); });

    m_audioMenu = menuBar()->addMenu(tr("&Audio"));
    m_subtitleMenu = menuBar()->addMenu(tr("&Subtitles"));

    // These entries outlive rebuildTrackMenus(), which clears both menus for each
    // file and puts them back after the track entries. A positive delay plays the
    // audio, or shows the subtitles, later.
    m_audioDelayMenu = new QMenu(tr("Audio &Delay"), this);
    createAction(m_audioDelayMenu, tr("Audio &Earlier (-0.1 s)"), {ks("Ctrl+-")},
                 [this] { adjustDelay(Delay::Audio, -kDelayStep); });
    createAction(m_audioDelayMenu, tr("Audio &Later (+0.1 s)"), {ks("Ctrl++"), ks("Ctrl+=")},
                 [this] { adjustDelay(Delay::Audio, kDelayStep); });
    m_audioDelayMenu->addSeparator();
    createAction(m_audioDelayMenu, tr("&Set Delay..."), {}, [this] { promptDelay(Delay::Audio); });
    createAction(m_audioDelayMenu, tr("&Reset Delay"), {}, [this] { setDelay(Delay::Audio, 0.0); });

    m_subtitleDelayMenu = new QMenu(tr("Subtitle &Delay"), this);
    createAction(m_subtitleDelayMenu, tr("Subtitles &Earlier (-0.1 s)"), {ks("Z")},
                 [this] { adjustDelay(Delay::Subtitle, -kDelayStep); });
    createAction(m_subtitleDelayMenu, tr("Subtitles &Later (+0.1 s)"), {ks("X")},
                 [this] { adjustDelay(Delay::Subtitle, kDelayStep); });
    m_subtitleDelayMenu->addSeparator();
    createAction(m_subtitleDelayMenu, tr("&Set Delay..."), {}, [this] { promptDelay(Delay::Subtitle); });
    createAction(m_subtitleDelayMenu, tr("&Reset Delay"), {}, [this] { setDelay(Delay::Subtitle, 0.0); });

    m_equalizerAction = createAction(m_audioMenu, tr("&Equalizer..."), {ks("Ctrl+E")},
                                     [this] { showEqualizer(); });
    m_equalizerToggleAction = createAction(m_audioMenu, tr("Equalizer &On"), {ks("Ctrl+Shift+E")},
                                           [this] { toggleEqualizer(); });
    m_equalizerToggleAction->setCheckable(true);

    m_chapterMenu = menuBar()->addMenu(tr("&Chapters"));
    m_prevChapterAction = createAction(m_chapterMenu, tr("&Previous Chapter"),
                                       {QKeySequence(Qt::Key_PageUp)}, [this] { previousChapter(); });
    m_nextChapterAction = createAction(m_chapterMenu, tr("&Next Chapter"),
                                       {QKeySequence(Qt::Key_PageDown)}, [this] { nextChapter(); });
    m_chapterMenu->addSeparator();

    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));
    createAction(viewMenu, tr("&Fullscreen"), {ks("F"), ks("F11")}, [this] { toggleFullscreen(); });
    QAction *playlistToggle = m_playlistDock->toggleViewAction();
    playlistToggle->setText(tr("&Playlist"));
    playlistToggle->setShortcut(ks("Ctrl+L"));
    viewMenu->addAction(playlistToggle);
    addAction(playlistToggle);
    QAction *chapterToggle = m_chapterDock->toggleViewAction();
    chapterToggle->setText(tr("Chapter &List"));
    chapterToggle->setShortcut(ks("Ctrl+Shift+C"));
    viewMenu->addAction(chapterToggle);
    addAction(chapterToggle);
    createAction(viewMenu, tr("&Mute"), {ks("M")}, [this] { m_video->command({"cycle", "mute"}); });
    createAction(viewMenu, tr("Volume &Up"), {ks("Up")}, [this] { adjustVolume(5); });
    createAction(viewMenu, tr("Volume &Down"), {ks("Down")}, [this] { adjustVolume(-5); });

    // Esc leaves fullscreen. It has no menu entry.
    auto *escape = new QAction(this);
    escape->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(escape, &QAction::triggered, this, [this] {
        if (isFullScreen())
            toggleFullscreen();
    });
    addAction(escape);

    QMenu *helpMenu = menuBar()->addMenu(tr("&Help"));
    createAction(helpMenu, tr("&Codec and Format Support..."), {ks("Ctrl+I")},
                 [this] { showCodecDialog(false); });
    createAction(helpMenu, tr("&Hardware Decode Check..."), {}, [this] { showCodecDialog(true); });
    createAction(helpMenu, tr("&About Spool"), {}, [this] { showAbout(); });
    createAction(helpMenu, tr("About &Qt"), {}, [] { QApplication::aboutQt(); });
}

void MainWindow::connectPlayer()
{
    connect(m_video, &MpvWidget::propertyChanged, this, &MainWindow::onPropertyChanged);
    connect(m_video, &MpvWidget::fileLoaded, this, &MainWindow::onFileLoaded);
    connect(m_video, &MpvWidget::commandFinished, this, &MainWindow::onCommandFinished);
    connect(m_video, &MpvWidget::playbackEnded, this, &MainWindow::onPlaybackEnded);
    connect(m_video, &MpvWidget::fileEnded, this, &MainWindow::endResume);
    connect(m_video, &MpvWidget::doubleClicked, this, &MainWindow::toggleFullscreen);
    connect(m_video, &MpvWidget::cursorActivity, this, &MainWindow::onCursorActivity);
    connect(m_video, &MpvWidget::wheelScrolled, this, [this](int steps) { adjustVolume(5 * steps); });

    using Format = MpvWidget::Format;
    m_video->observe(QStringLiteral("time-pos"), Format::Double);
    m_video->observe(QStringLiteral("duration"), Format::Double);
    m_video->observe(QStringLiteral("pause"), Format::Flag);
    m_video->observe(QStringLiteral("volume"), Format::Double);
    m_video->observe(QStringLiteral("mute"), Format::Flag);
    m_video->observe(QStringLiteral("speed"), Format::Double);
    m_video->observe(QStringLiteral("media-title"), Format::String);
    m_video->observe(QStringLiteral("playlist-count"), Format::Int);
    m_video->observe(QStringLiteral("playlist-pos"), Format::Int);
    m_video->observe(QStringLiteral("track-list"), Format::None);
    m_video->observe(QStringLiteral("chapter-list"), Format::None);
    m_video->observe(QStringLiteral("chapter"), Format::Int);
    // Time options: mpv reports "no" while a loop point is not set.
    m_video->observe(QStringLiteral("ab-loop-a"), Format::String);
    m_video->observe(QStringLiteral("ab-loop-b"), Format::String);
    m_video->observe(QStringLiteral("aid"), Format::String);
    m_video->observe(QStringLiteral("sid"), Format::String);
    m_video->observe(QStringLiteral("hwdec-current"), Format::String);
    m_video->observe(QStringLiteral("idle-active"), Format::Flag);
    m_video->observe(QStringLiteral("audio-delay"), Format::Double);
    m_video->observe(QStringLiteral("sub-delay"), Format::Double);
    m_video->observe(QStringLiteral("loop-file"), Format::String);
    m_video->observe(QStringLiteral("loop-playlist"), Format::String);
    // The equalizer leaves out bands above half the sample rate.
    m_video->observe(QStringLiteral("audio-params/samplerate"), Format::Int);

    m_inhibitor = new IdleInhibitor(this);
#ifndef Q_OS_WIN
    m_inhibitor->setWaylandBridge(WaylandBridge::instance());
#endif
    connect(m_inhibitor, &IdleInhibitor::unavailable, this, [this] {
        statusBar()->showMessage(
            tr("The system did not accept the request to keep the screen on, so the screen may turn off during video."),
            15000);
    });

#ifdef Q_OS_WIN
    m_mediaKeys = new MediaKeys(this);
    connect(m_mediaKeys, &MediaKeys::playPause, this, [this] { m_video->command({"cycle", "pause"}); });
    connect(m_mediaKeys, &MediaKeys::stop, this, [this] { m_video->command({"stop"}); });
    connect(m_mediaKeys, &MediaKeys::next, this, [this] { m_video->command({"playlist-next"}); });
    connect(m_mediaKeys, &MediaKeys::previous, this, [this] { m_video->command({"playlist-prev"}); });
#else
    // Without a session bus there is no MPRIS, and Spool works the same without it.
    auto *mpris = new MprisService(m_video, this, this);
    if (mpris->start()) {
        m_mpris = mpris;
        connect(mpris, &MprisService::openRequested, this, [this](const QString &target) { openPaths({target}, false); });
        connect(mpris, &MprisService::shuffleRequested, this, &MainWindow::setShuffle);
        connect(mpris, &MprisService::fullscreenRequested, this, [this](bool on) {
            if (on != isFullScreen())
                toggleFullscreen();
        });
    } else {
        delete mpris;
    }
#endif
}

void MainWindow::onPropertyChanged(const QString &name, const QVariant &value)
{
    if (name == QLatin1String("time-pos")) {
        const double position = value.isValid() ? value.toDouble() : 0.0;
        if (value.isValid() && !m_resumeKey.isEmpty())
            m_resumePosition = position;
        m_timeLabel->setText(formatTime(position));
        if (!m_seek->isSliderDown())
            m_seek->setValue(static_cast<int>(std::min(position * 1000.0, 2.0e9)));
    } else if (name == QLatin1String("duration")) {
        const double duration = value.isValid() ? value.toDouble() : 0.0;
        if (duration > 0.0 && !m_resumeKey.isEmpty())
            m_resumeDuration = duration;
        m_seek->setRange(0, static_cast<int>(std::min(std::max(duration, 0.0) * 1000.0, 2.0e9)));
        m_durationLabel->setText(formatTime(duration));
    } else if (name == QLatin1String("pause")) {
        m_paused = value.toBool();
        updatePlayButton();
        updateInhibition();
        if (m_paused)
            rememberPosition();
    } else if (name == QLatin1String("idle-active")) {
        m_idle = value.toBool();
        if (m_idle) {
            m_seek->setRange(0, 0);
            m_timeLabel->setText(formatTime(0));
            m_durationLabel->setText(formatTime(0));
            m_chapterTimer->start();
            // Loop points are positions in one file, so they end with it.
            if (m_loopA >= 0.0 || m_loopB >= 0.0)
                setLoopPoints(-1.0, -1.0);
        }
        updateLoopState();
        updatePlayButton();
        updateInfoLabel();
        updateInhibition();
#ifdef Q_OS_WIN
        // An idle player has no use for the media keys, and another player may.
        if (m_mediaKeys)
            m_mediaKeys->setActive(!m_idle);
#endif
    } else if (name == QLatin1String("volume")) {
        if (value.isValid()) {
            const QSignalBlocker blocker(m_volume);
            m_volume->setValue(static_cast<int>(std::lround(value.toDouble())));
        }
    } else if (name == QLatin1String("mute")) {
        const bool muted = value.toBool();
        m_muteButton->setChecked(muted);
        applyIcon(m_muteButton, muted ? "audio-volume-muted" : "audio-volume-high", tr("Mute"));
    } else if (name == QLatin1String("speed")) {
        m_speed = value.isValid() ? value.toDouble() : 1.0;
        updateInfoLabel();
    } else if (name == QLatin1String("media-title")) {
        const QString title = value.toString();
        setWindowTitle(title.isEmpty() ? QStringLiteral("Spool") : title + QStringLiteral(" - Spool"));
    } else if (name == QLatin1String("playlist-count")) {
        rebuildPlaylist();
    } else if (name == QLatin1String("playlist-pos")) {
        const int previous = m_playlistPos;
        m_playlistPos = value.isValid() ? value.toInt() : -1;
        // With Shuffle and Repeat Playlist, mpv shuffles the list again when it
        // wraps around to the first entry, which the list on screen has to show.
        if (m_shuffle && m_playlistPos == 0 && previous > 0 && previous == m_playlist->count() - 1)
            rebuildPlaylist();
        // Moves and removals made here have already set the position, and the list
        // shows the selection that went with them, which this would replace.
        if (m_playlistPos != previous)
            updatePlaylistHighlight();
    } else if (name == QLatin1String("track-list") || name == QLatin1String("aid")
               || name == QLatin1String("sid")) {
        m_trackTimer->start();
    } else if (name == QLatin1String("chapter-list")) {
        m_chapterTimer->start();
    } else if (name == QLatin1String("chapter")) {
        m_chapter = value.isValid() ? value.toInt() : -1;
        updateChapterState();
    } else if (name == QLatin1String("ab-loop-a") || name == QLatin1String("ab-loop-b")) {
        bool isTime = false;
        const double seconds = value.toString().toDouble(&isTime); // "no" is not a number
        (name == QLatin1String("ab-loop-a") ? m_loopA : m_loopB) = isTime ? seconds : -1.0;
        updateLoopState();
    } else if (name == QLatin1String("loop-file") || name == QLatin1String("loop-playlist")) {
        // "no", "inf", or a count. Any count other than "no" repeats.
        (name == QLatin1String("loop-file") ? m_loopFile : m_loopPlaylist) =
            value.isValid() ? value.toString() : QStringLiteral("no");
        QAction *checked = m_loopFile != QLatin1String("no")       ? m_repeatFileAction
                           : m_loopPlaylist != QLatin1String("no") ? m_repeatPlaylistAction
                                                                   : m_repeatOffAction;
        checked->setChecked(true);
        // mpv shuffles again each time a repeating playlist wraps around, so the
        // order from before is gone and Shuffle off can no longer restore it.
        if (m_shuffle && m_loopPlaylist != QLatin1String("no"))
            m_shuffleClean = false;
    } else if (name == QLatin1String("audio-delay")) {
        m_audioDelay = value.isValid() ? value.toDouble() : 0.0;
        updateDelayState();
    } else if (name == QLatin1String("sub-delay")) {
        m_subtitleDelay = value.isValid() ? value.toDouble() : 0.0;
        updateDelayState();
    } else if (name == QLatin1String("audio-params/samplerate")) {
        const int rate = value.isValid() ? value.toInt() : 0;
        if (rate > 0 && rate != m_sampleRate) {
            m_sampleRate = rate;
            // At once rather than through the slider timer: until the chain is
            // rebuilt, mpv runs the old one, which can hold bands this rate cannot.
            m_equalizerTimer->stop();
            applyEqualizer();
        }
    } else if (name == QLatin1String("hwdec-current")) {
        m_hwdecCurrent = value.toString();
        updateInfoLabel();

        // A specific decoder was chosen but mpv fell back to software. Say so, because
        // otherwise the picture looks fine and the choice appears to work.
        const bool specificChoice = m_hwdecMode != QLatin1String("auto-safe") && m_hwdecMode != QLatin1String("no");
        if (specificChoice && m_hwdecCurrent == QLatin1String("no")
            && !m_video->stringValue(QStringLiteral("video-format")).isEmpty()) {
            statusBar()->showMessage(
                tr("Hardware decoder \"%1\" was requested, but this file is decoded in software. "
                   "The GPU or driver may not support this codec. See Help > Hardware Decode Check.")
                    .arg(m_hwdecMode),
                15000);
        }
    }
}

void MainWindow::onFileLoaded()
{
    statusBar()->clearMessage();
    updateInfoLabel();
    m_trackTimer->start();
    m_chapterTimer->start();
    // mpv keeps loop points across files, but a position from the last file
    // means nothing in this one.
    if (m_loopA >= 0.0 || m_loopB >= 0.0)
        setLoopPoints(-1.0, -1.0);
    // Likewise for the delays. They fix one file's sync, and mpv would carry
    // them over to the next file.
    if (isDelaySet(m_audioDelay))
        setDelay(Delay::Audio, 0.0, false);
    if (isDelaySet(m_subtitleDelay))
        setDelay(Delay::Subtitle, 0.0, false);
    beginResume(true);
}

void MainWindow::onPlaybackEnded(bool error, const QString &message)
{
    if (!error)
        return;
    statusBar()->showMessage(
        tr("Playback error: %1. Help > Codec and Format Support shows what this FFmpeg build can decode.")
            .arg(message),
        15000);
}

void MainWindow::onCursorActivity()
{
    if (!isFullScreen())
        return;
    m_controls->show();
    m_video->unsetCursor();
    m_hideTimer->start();
}

void MainWindow::hideControlsIfIdle()
{
    if (!isFullScreen())
        return;
    if (m_controls->underMouse()) {
        m_hideTimer->start();
        return;
    }
    m_controls->hide();
    m_video->setCursor(Qt::BlankCursor);
}

void MainWindow::rebuildTrackMenus()
{
    m_audioMenu->clear();
    m_subtitleMenu->clear();

    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("track-list/count"), 0));
    bool anyAudio = false;
    bool anySubtitle = false;
    bool subtitleSelected = false;

    QAction *disableSubtitles = m_subtitleMenu->addAction(tr("Disable"));
    disableSubtitles->setCheckable(true);
    connect(disableSubtitles, &QAction::triggered, this,
            [this] { m_video->setValue(QStringLiteral("sid"), QStringLiteral("no")); });
    m_subtitleMenu->addSeparator();

    for (int i = 0; i < count; ++i) {
        const QString base = QStringLiteral("track-list/%1/").arg(i);
        const QString type = m_video->stringValue(base + QStringLiteral("type"));
        if (type != QLatin1String("audio") && type != QLatin1String("sub"))
            continue;

        const int id = static_cast<int>(m_video->doubleValue(base + QStringLiteral("id"), -1));
        const bool selected = m_video->stringValue(base + QStringLiteral("selected")) == QLatin1String("yes");
        const QString language = m_video->stringValue(base + QStringLiteral("lang"));
        const QString title = m_video->stringValue(base + QStringLiteral("title"));
        const QString codec = m_video->stringValue(base + QStringLiteral("codec"));

        QStringList parts;
        if (!language.isEmpty())
            parts << language;
        if (!title.isEmpty())
            parts << title;
        if (!codec.isEmpty())
            parts << QStringLiteral("[%1]").arg(codec);
        const QString label = QStringLiteral("%1: %2")
                                  .arg(id)
                                  .arg(parts.isEmpty() ? tr("Track") : parts.join(QLatin1Char(' ')));

        const bool isAudio = type == QLatin1String("audio");
        QAction *action = (isAudio ? m_audioMenu : m_subtitleMenu)->addAction(label);
        action->setCheckable(true);
        action->setChecked(selected);
        const QString property = isAudio ? QStringLiteral("aid") : QStringLiteral("sid");
        connect(action, &QAction::triggered, this, [this, property, id] {
            m_video->setValue(property, QString::number(id));
        });

        if (isAudio) {
            anyAudio = true;
        } else {
            anySubtitle = true;
            subtitleSelected = subtitleSelected || selected;
        }
    }

    if (!anyAudio) {
        QAction *none = m_audioMenu->addAction(tr("No audio tracks"));
        none->setEnabled(false);
    }
    disableSubtitles->setChecked(!subtitleSelected);
    disableSubtitles->setEnabled(anySubtitle);

    m_subtitleMenu->addSeparator();
    QAction *load = m_subtitleMenu->addAction(tr("Load Subtitle File..."));
    connect(load, &QAction::triggered, this, [this] { loadSubtitle(); });
    m_subtitleMenu->addMenu(m_subtitleDelayMenu);

    m_audioMenu->addSeparator();
    m_audioMenu->addMenu(m_audioDelayMenu);
    m_audioMenu->addSeparator();
    m_audioMenu->addAction(m_equalizerAction);
    m_audioMenu->addAction(m_equalizerToggleAction);
}

void MainWindow::rebuildPlaylist()
{
    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    // Clearing scrolls to the top. A move or a new order keeps the number of rows and
    // the place the user was looking at.
    const int scrolled = m_playlist->verticalScrollBar()->value();
    const bool sameSize = count == m_playlist->count();
    m_playlist->clear();
    for (int i = 0; i < count; ++i) {
        const QString base = QStringLiteral("playlist/%1/").arg(i);
        const QString filename = m_video->stringValue(base + QStringLiteral("filename"));
        QString title = m_video->stringValue(base + QStringLiteral("title"));
        if (title.isEmpty()) {
            title = filename.contains(QStringLiteral("://")) ? filename
                                                              : QFileInfo(filename).fileName();
        }
        auto *item = new QListWidgetItem(title, m_playlist);
        item->setToolTip(filename);
    }
    updatePlaylistHighlight();
    if (sameSize)
        m_playlist->verticalScrollBar()->setValue(scrolled);
}

void MainWindow::updatePlaylistHighlight()
{
    for (int row = 0; row < m_playlist->count(); ++row) {
        QListWidgetItem *item = m_playlist->item(row);
        QFont font = item->font();
        font.setBold(row == m_playlistPos);
        item->setFont(font);
    }
    if (m_playlistPos >= 0 && m_playlistPos < m_playlist->count()) {
        // The row that plays is also the selected one, unless the user has a group
        // of rows selected to move or remove, which stays as it is.
        const bool keepSelection = m_playlist->selectedItems().size() > 1;
        m_playlist->setCurrentRow(m_playlistPos,
                                  keepSelection ? QItemSelectionModel::NoUpdate : QItemSelectionModel::ClearAndSelect);
    }
}

void MainWindow::rebuildChapters()
{
    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("chapter-list/count"), 0));

    m_chapterTimes.clear();
    m_chapterTitles.clear();
    for (int i = 0; i < count; ++i) {
        const QString base = QStringLiteral("chapter-list/%1/").arg(i);
        QString title = m_video->stringValue(base + QStringLiteral("title")).trimmed();
        if (title.isEmpty())
            title = tr("Chapter %1").arg(i + 1);
        m_chapterTitles << title;
        m_chapterTimes << m_video->doubleValue(base + QStringLiteral("time"), 0.0);
    }

    m_chapterList->clear();
    for (int i = 0; i < count; ++i) {
        auto *item = new QTreeWidgetItem(
            m_chapterList,
            QStringList{formatChapterTime(m_chapterTimes.at(i)), m_chapterTitles.at(i)});
        item->setTextAlignment(0, Qt::AlignRight | Qt::AlignVCenter);
        item->setToolTip(1, m_chapterTitles.at(i));
    }
    m_chapterList->resizeColumnToContents(0);

    QVector<int> marks;
    for (const double time : std::as_const(m_chapterTimes)) {
        if (time >= kMinChapterMarkTime)
            marks << static_cast<int>(std::min(time * 1000.0, 2.0e9));
    }
    m_seek->setChapterMarks(marks);

    // Rebuild the dynamic part of the Chapters menu: one entry per chapter.
    for (QAction *action : std::as_const(m_chapterMenuActions)) {
        m_chapterMenu->removeAction(action);
        delete action;
    }
    m_chapterMenuActions.clear();

    if (count == 0) {
        QAction *none = m_chapterMenu->addAction(tr("No chapters"));
        none->setEnabled(false);
        m_chapterMenuActions << none;
    }
    const int shown = std::min(count, kMaxChapterMenuEntries);
    const int titleWidth = m_chapterMenu->fontMetrics().averageCharWidth() * 48;
    for (int i = 0; i < shown; ++i) {
        // "&" starts a mnemonic in a menu, so a title such as "Q&A" has to double it.
        QString title = m_chapterMenu->fontMetrics().elidedText(m_chapterTitles.at(i), Qt::ElideRight,
                                                                titleWidth);
        title.replace(QLatin1Char('&'), QStringLiteral("&&"));
        // The text after the tab is drawn right-aligned, like a shortcut.
        QAction *action = m_chapterMenu->addAction(
            QStringLiteral("%1. %2\t%3").arg(i + 1).arg(title, formatChapterTime(m_chapterTimes.at(i))));
        action->setCheckable(true);
        action->setData(i);
        connect(action, &QAction::triggered, this, [this, i] {
            goToChapter(i);
            updateChapterState(); // keeps the check mark on the current chapter
        });
        m_chapterMenuActions << action;
    }
    if (count > shown) {
        m_chapterMenu->addSeparator();
        m_chapterMenuActions << m_chapterMenu->actions().constLast();
        QAction *more = m_chapterMenu->addAction(
            tr("%1 more chapters in the Chapter List (Ctrl+Shift+C)").arg(count - shown));
        more->setEnabled(false);
        m_chapterMenuActions << more;
    }

    updateChapterState();
}

void MainWindow::updateChapterState()
{
    const int count = static_cast<int>(m_chapterTimes.size());
    const bool valid = m_chapter >= 0 && m_chapter < count;

    m_prevChapterAction->setEnabled(count > 0);
    m_nextChapterAction->setEnabled(count > 0);

    for (int row = 0; row < m_chapterList->topLevelItemCount(); ++row) {
        QTreeWidgetItem *item = m_chapterList->topLevelItem(row);
        QFont font = item->font(1);
        font.setBold(row == m_chapter);
        item->setFont(0, font);
        item->setFont(1, font);
    }
    if (valid) {
        QTreeWidgetItem *item = m_chapterList->topLevelItem(m_chapter);
        if (item) {
            m_chapterList->setCurrentItem(item);
            m_chapterList->scrollToItem(item);
        }
    }

    for (QAction *action : std::as_const(m_chapterMenuActions)) {
        bool isChapter = false;
        const int index = action->data().toInt(&isChapter);
        if (isChapter && action->isCheckable())
            action->setChecked(index == m_chapter);
    }

    if (valid) {
        const QString title = m_chapterLabel->fontMetrics().elidedText(
            m_chapterTitles.at(m_chapter), Qt::ElideRight,
            m_chapterLabel->fontMetrics().averageCharWidth() * 40);
        m_chapterLabel->setText(tr("Chapter %1 of %2: %3").arg(m_chapter + 1).arg(count).arg(title));
        m_chapterLabel->show();
    } else {
        m_chapterLabel->hide();
    }
}

void MainWindow::goToChapter(int index)
{
    if (m_chapterTimes.isEmpty())
        return;
    index = std::clamp(index, 0, static_cast<int>(m_chapterTimes.size()) - 1);
    m_video->setValue(QStringLiteral("chapter"), QString::number(index));
}

void MainWindow::previousChapter()
{
    if (m_chapterTimes.isEmpty())
        return;
    if (m_chapter < 0) {
        // Before the first chapter starts: go back to the start of the file.
        m_video->command({"seek", "0", "absolute+exact"});
        return;
    }
    const double position = m_video->doubleValue(QStringLiteral("time-pos"), 0.0);
    const double chapterStart = m_chapterTimes.value(m_chapter, 0.0);
    if (m_chapter > 0 && position - chapterStart <= kRestartChapterAfter)
        goToChapter(m_chapter - 1);
    else
        goToChapter(m_chapter);
}

void MainWindow::nextChapter()
{
    if (m_chapterTimes.isEmpty())
        return;
    // On the last chapter there is nothing to move to, so this does nothing
    // rather than skipping to the next file in the playlist.
    if (m_chapter + 1 < m_chapterTimes.size())
        goToChapter(m_chapter + 1);
}

void MainWindow::setLoopPoints(double a, double b)
{
    // A negative value clears that point. mpv reports a cleared point as "no".
    const auto text = [](double seconds) {
        return seconds >= 0.0 ? QString::number(seconds, 'f', 3) : QStringLiteral("no");
    };
    m_video->setValue(QStringLiteral("ab-loop-a"), text(a));
    m_video->setValue(QStringLiteral("ab-loop-b"), text(b));
}

// One key does the whole job, as in mpv: the first press marks the start, the
// second marks the end and starts looping, the third clears the loop.
void MainWindow::cycleLoop()
{
    if (m_idle)
        return;
    const double position = m_video->doubleValue(QStringLiteral("time-pos"), -1.0);
    if (position < 0.0)
        return;

    if (m_loopA < 0.0 && m_loopB < 0.0) {
        setLoopPoints(position, -1.0);
        notify(tr("Loop start set at %1. Press L again to set the end.").arg(formatPreciseTime(position)),
               tr("Loop start %1").arg(formatPreciseTime(position)));
    } else if (m_loopA >= 0.0 && m_loopB < 0.0) {
        if (std::abs(position - m_loopA) < kMinLoopLength) {
            notify(tr("Move away from the loop start before setting the end."));
            return;
        }
        // Marking the end before the start means the user wants the stretch between them.
        const double a = std::min(position, m_loopA);
        const double b = std::max(position, m_loopA);
        setLoopPoints(a, b);
        notify(tr("Looping from %1 to %2. Press L to clear the loop.")
                   .arg(formatPreciseTime(a), formatPreciseTime(b)),
               tr("Loop %1 to %2").arg(formatPreciseTime(a), formatPreciseTime(b)));
    } else {
        clearLoop();
    }
}

void MainWindow::clearLoop()
{
    if (m_loopA < 0.0 && m_loopB < 0.0)
        return;
    setLoopPoints(-1.0, -1.0);
    notify(tr("A-B loop cleared."), tr("Loop cleared"));
}

void MainWindow::updateLoopState()
{
    const auto milliseconds = [](double seconds) {
        return seconds >= 0.0 ? static_cast<int>(std::min(seconds * 1000.0, 2.0e9)) : -1;
    };
    m_seek->setLoopRange(milliseconds(m_loopA), milliseconds(m_loopB));

    const bool hasA = m_loopA >= 0.0;
    const bool hasB = m_loopB >= 0.0;
    if (hasA && hasB) {
        m_loopLabel->setText(tr("A-B loop: %1 to %2")
                                 .arg(formatPreciseTime(std::min(m_loopA, m_loopB)),
                                      formatPreciseTime(std::max(m_loopA, m_loopB))));
    } else if (hasA) {
        m_loopLabel->setText(tr("A-B loop: start %1, end not set").arg(formatPreciseTime(m_loopA)));
    } else if (hasB) {
        m_loopLabel->setText(tr("A-B loop: end %1, start not set").arg(formatPreciseTime(m_loopB)));
    }
    m_loopLabel->setVisible(hasA || hasB);

    // The menu entry always says what the next press of L will do.
    if (hasA && !hasB)
        m_loopAction->setText(tr("Set Loop &End (B)"));
    else if (hasA || hasB)
        m_loopAction->setText(tr("Clear A-B &Loop"));
    else
        m_loopAction->setText(tr("Set Loop &Start (A)"));
    m_loopAction->setEnabled(!m_idle);
    m_clearLoopAction->setEnabled(hasA || hasB);
}

QString MainWindow::screenshotDirectory() const
{
    QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty())
        pictures = QDir::homePath();
    return QDir(pictures).filePath(QStringLiteral("Spool"));
}

// "<video name>_<hh-mm-ss.mmm>.png", with a counter when that name is taken, so
// a screenshot never replaces an earlier one, including one still being written.
QString MainWindow::uniqueScreenshotPath(const QString &directory) const
{
    QString name = fileNamePart(m_video->stringValue(QStringLiteral("filename/no-ext")));
    if (name.isEmpty())
        name = fileNamePart(m_video->stringValue(QStringLiteral("media-title")));
    if (name.isEmpty())
        name = QStringLiteral("Spool");

    const double position = std::max(0.0, m_video->doubleValue(QStringLiteral("time-pos"), 0.0));
    const qint64 millis = qRound64(position * 1000.0);
    const QString stamp = QStringLiteral("%1-%2-%3.%4")
                              .arg(millis / 3600000, 2, 10, QLatin1Char('0'))
                              .arg(millis / 60000 % 60, 2, 10, QLatin1Char('0'))
                              .arg(millis / 1000 % 60, 2, 10, QLatin1Char('0'))
                              .arg(millis % 1000, 3, 10, QLatin1Char('0'));

    const QDir dir(directory);
    const QString base = QStringLiteral("%1_%2").arg(name, stamp);
    QStringList inFlight;
    for (const PendingScreenshot &pending : m_pendingScreenshots)
        inFlight << pending.path;
    QString path = dir.filePath(base + QStringLiteral(".png"));
    for (int n = 2; (QFileInfo::exists(path) || inFlight.contains(path)) && n < 10000; ++n)
        path = dir.filePath(base + QStringLiteral("_%1.png").arg(n)); // not %1_%2, since base can hold a "%2"
    return path;
}

void MainWindow::takeScreenshot(bool withSubtitles)
{
    if (m_idle || m_video->stringValue(QStringLiteral("video-format")).isEmpty()) {
        notify(tr("There is no video to capture."));
        return;
    }

    const QString directory = screenshotDirectory();
    if (!QDir().mkpath(directory)) {
        notify(tr("Could not create the screenshot folder %1.").arg(QDir::toNativeSeparators(directory)));
        return;
    }

    const QString path = uniqueScreenshotPath(directory);

    // SPOOL_SCREENSHOT_METHOD=mpv or =render forces one method, for diagnosing.
    // By default mpv's screenshot command goes first, because it writes the
    // decoded frame itself. The renderer capture takes over when mpv cannot.
    const QByteArray method = qgetenv("SPOOL_SCREENSHOT_METHOD").trimmed().toLower();
    const QString hwdec = m_video->stringValue(QStringLiteral("hwdec-current"));
    const bool knownToFail = !hwdec.isEmpty() && hwdec == m_renderCaptureHwdec;
    if (method == "render" || (method != "mpv" && knownToFail)) {
        saveScreenshotFromRenderer(path, withSubtitles, QString());
        return;
    }

    const quint64 id = m_video->commandWithReply(
        {"screenshot-to-file", path, withSubtitles ? "subtitles" : "video"});
    if (id == 0) {
        notify(tr("Could not start the screenshot."));
        return;
    }
    m_pendingScreenshots.insert(id, {path, withSubtitles});
}

void MainWindow::announceScreenshotSaved(const QString &path)
{
    // The file name comes first: the status bar shares its width with the
    // labels on the right and cuts a long message at the end.
    const QFileInfo info(path);
    notify(tr("Screenshot saved: %1 (in %2)")
               .arg(info.fileName(), QDir::toNativeSeparators(info.absolutePath())),
           tr("Screenshot saved"));
}

bool MainWindow::saveScreenshotFromRenderer(const QString &path, bool withSubtitles,
                                            const QString &mpvError)
{
    // The renderer draws subtitles whenever they are visible, so hide them for
    // the instant of the capture when none were asked for.
    QString subVisibility;
    if (!withSubtitles) {
        subVisibility = m_video->stringValue(QStringLiteral("sub-visibility"));
        m_video->setValue(QStringLiteral("sub-visibility"), QStringLiteral("no"));
    }
    QString error;
    const QImage image = m_video->captureFrame(&error);
    if (!withSubtitles) {
        m_video->setValue(QStringLiteral("sub-visibility"),
                          subVisibility.isEmpty() ? QStringLiteral("yes") : subVisibility);
    }

    if (!image.isNull() && !image.save(path, "PNG", 80))
        error = tr("could not write the file");
    else if (!image.isNull()) {
        announceScreenshotSaved(path);
        return true;
    }

    const QString reason = mpvError.isEmpty() ? tr("Spool's capture: %1").arg(error)
                                              : tr("mpv: %1; Spool's capture: %2").arg(mpvError, error);
    notify(tr("Screenshot failed (%1). More detail is in the log on standard error.").arg(reason),
           tr("Screenshot failed"));
    return false;
}

void MainWindow::onCommandFinished(quint64 id, bool ok, const QString &error)
{
    if (id == m_equalizerCommandId) {
        m_equalizerCommandId = 0;
        if (!ok) {
            m_equalizerGraph.clear(); // the next change tries again
            notify(tr("The equalizer could not be applied (mpv: %1). The reason is in the log on standard error.")
                       .arg(error),
                   tr("Equalizer failed"));
        }
        return;
    }
    if (!m_pendingScreenshots.contains(id))
        return;
    const PendingScreenshot pending = m_pendingScreenshots.take(id);
    if (ok) {
        announceScreenshotSaved(pending.path);
        return;
    }

    // mpv logs its reason on standard error. The short error code does not carry
    // it, and it is not always something Spool can work around. NVDEC frames, for
    // one, stay in GPU memory and mpv's screenshot code cannot convert them.
    if (qgetenv("SPOOL_SCREENSHOT_METHOD").trimmed().toLower() == "mpv") {
        notify(tr("Screenshot failed (mpv: %1). The reason is in the log on standard error.").arg(error),
               tr("Screenshot failed"));
        return;
    }
    const QString hwdec = m_video->stringValue(QStringLiteral("hwdec-current"));
    if (saveScreenshotFromRenderer(pending.path, pending.withSubtitles, error)
        && !hwdec.isEmpty() && hwdec != QLatin1String("no")) {
        m_renderCaptureHwdec = hwdec;
    }
}

void MainWindow::openScreenshotFolder()
{
    const QString directory = screenshotDirectory();
    QDir().mkpath(directory);
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
        notify(tr("Could not open %1 in a file manager.").arg(QDir::toNativeSeparators(directory)));
}

void MainWindow::setDelay(Delay which, double seconds, bool announce)
{
    if (!std::isfinite(seconds))
        return;
    const bool audio = which == Delay::Audio;
    const double limit = audio ? kMaxAudioDelay : kMaxSubtitleDelay;
    seconds = std::round(std::clamp(seconds, -limit, limit) * 1000.0) / 1000.0;
    if (seconds == 0.0)
        seconds = 0.0; // not -0.0
    (audio ? m_audioDelay : m_subtitleDelay) = seconds;
    m_video->setValue(audio ? QStringLiteral("audio-delay") : QStringLiteral("sub-delay"),
                      QString::number(seconds, 'f', 3));
    updateDelayState();
    if (announce) {
        notify((audio ? tr("Audio delay: %1") : tr("Subtitle delay: %1")).arg(formatDelay(seconds)));
    }
}

void MainWindow::adjustDelay(Delay which, double deltaSeconds)
{
    setDelay(which, (which == Delay::Audio ? m_audioDelay : m_subtitleDelay) + deltaSeconds);
}

void MainWindow::promptDelay(Delay which)
{
    const bool audio = which == Delay::Audio;
    const double limit = audio ? kMaxAudioDelay : kMaxSubtitleDelay;
    bool ok = false;
    const double value = QInputDialog::getDouble(
        this, audio ? tr("Audio Delay") : tr("Subtitle Delay"),
        audio ? tr("Seconds. Positive values play the audio later, negative values earlier:")
              : tr("Seconds. Positive values show the subtitles later, negative values earlier:"),
        audio ? m_audioDelay : m_subtitleDelay, -limit, limit, 3, &ok, Qt::WindowFlags(), kDelayStep);
    if (ok)
        setDelay(which, value);
}

void MainWindow::updateDelayState()
{
    m_audioDelayMenu->setTitle(isDelaySet(m_audioDelay)
                                   ? tr("Audio &Delay (%1)").arg(formatDelay(m_audioDelay))
                                   : tr("Audio &Delay"));
    m_subtitleDelayMenu->setTitle(isDelaySet(m_subtitleDelay)
                                      ? tr("Subtitle &Delay (%1)").arg(formatDelay(m_subtitleDelay))
                                      : tr("Subtitle &Delay"));

    QStringList parts;
    if (isDelaySet(m_audioDelay))
        parts << tr("audio %1").arg(formatDelay(m_audioDelay));
    if (isDelaySet(m_subtitleDelay))
        parts << tr("subtitles %1").arg(formatDelay(m_subtitleDelay));
    m_delayLabel->setText(tr("Delay: %1").arg(parts.join(QStringLiteral(", "))));
    m_delayLabel->setVisible(!parts.isEmpty());
}

void MainWindow::setRepeat(const QString &loopFile, const QString &loopPlaylist)
{
    m_video->setValue(QStringLiteral("loop-file"), loopFile);
    m_video->setValue(QStringLiteral("loop-playlist"), loopPlaylist);
}

void MainWindow::showEqualizer()
{
    if (!m_equalizerDialog) {
        m_equalizerDialog = new EqualizerDialog(m_equalizer, this);
        connect(m_equalizerDialog, &EqualizerDialog::settingsChanged, this, &MainWindow::onEqualizerChanged);
    } else {
        m_equalizerDialog->setSettings(m_equalizer);
    }
    m_equalizerDialog->show();
    m_equalizerDialog->raise();
    m_equalizerDialog->activateWindow();
}

void MainWindow::showVideoSettings()
{
    if (!m_videoSettingsDialog)
        m_videoSettingsDialog = new VideoSettingsDialog(m_video, this);
    m_videoSettingsDialog->show();
    m_videoSettingsDialog->raise();
    m_videoSettingsDialog->activateWindow();
}

void MainWindow::onEqualizerChanged(const EqualizerSettings &settings)
{
    m_equalizer = settings;
    m_equalizer.save();
    m_equalizerToggleAction->setChecked(settings.enabled);
    m_equalizerTimer->start();
}

void MainWindow::toggleEqualizer()
{
    m_equalizer.enabled = m_equalizerToggleAction->isChecked();
    m_equalizer.save();
    if (m_equalizerDialog)
        m_equalizerDialog->setSettings(m_equalizer);
    m_equalizerTimer->start();
    notify(!m_equalizer.enabled ? tr("Equalizer off")
           : m_equalizer.isFlat() ? tr("Equalizer on, every band is at 0 dB")
                                  : tr("Equalizer on"));
}

void MainWindow::applyEqualizer()
{
    const QString graph = m_equalizer.filterGraph(m_sampleRate);
    if (graph == m_equalizerGraph)
        return; // this chain is already in place
    m_equalizerGraph = graph;

    // Removing a label that is not in the list is harmless, and only Spool's own
    // filter is touched, so an "af" the user passed through SPOOL_MPV_OPTIONS stays.
    m_video->command({QStringLiteral("af"), QStringLiteral("remove"), QStringLiteral("@spoolEq")});
    if (graph.isEmpty())
        return;
    m_equalizerCommandId = m_video->commandWithReply(
        {QStringLiteral("af"), QStringLiteral("add"), QStringLiteral("@spoolEq:lavfi=[") + graph + QStringLiteral("]")});
    if (m_equalizerCommandId == 0) {
        m_equalizerGraph.clear();
        notify(tr("The equalizer could not be applied. mpv did not accept the filter."),
               tr("Equalizer failed"));
    }
}

void MainWindow::notify(const QString &text, const QString &osdText)
{
    statusBar()->showMessage(text, 6000);
    if (isFullScreen())
        showToast(osdText.isEmpty() ? text : osdText);
}

// A label on top of the video rather than mpv's own on-screen text, so that it
// never ends up in a screenshot taken with Spool's renderer.
void MainWindow::showToast(const QString &text)
{
    if (!m_toast) {
        m_toast = new QLabel(m_video);
        m_toast->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_toast->setStyleSheet(QStringLiteral(
            "QLabel { background: rgba(0, 0, 0, 190); color: white; padding: 8px 14px;"
            " border-radius: 6px; }"));
        QFont font = m_toast->font();
        font.setPointSizeF(font.pointSizeF() * 1.4);
        m_toast->setFont(font);
        m_toastTimer = new QTimer(this);
        m_toastTimer->setSingleShot(true);
        m_toastTimer->setInterval(2500);
        connect(m_toastTimer, &QTimer::timeout, m_toast, &QWidget::hide);
    }
    m_toast->setText(text);
    m_toast->adjustSize();
    m_toast->move(20, 20);
    m_toast->raise();
    m_toast->show();
    m_toastTimer->start();
}

void MainWindow::updatePlayButton()
{
    const bool showPlay = m_idle || m_paused;
    applyIcon(m_playButton, showPlay ? "media-playback-start" : "media-playback-pause",
              showPlay ? tr("Play") : tr("Pause"));
    m_playPauseAction->setText(showPlay ? tr("&Play") : tr("&Pause"));
}

void MainWindow::updateInfoLabel()
{
    if (m_idle) {
        m_infoLabel->clear();
        return;
    }

    QStringList parts;
    const QString container = m_video->stringValue(QStringLiteral("file-format"));
    if (!container.isEmpty())
        parts << container;

    const QString videoCodec = m_video->stringValue(QStringLiteral("video-format"));
    if (!videoCodec.isEmpty()) {
        const int width = static_cast<int>(m_video->doubleValue(QStringLiteral("video-params/w")));
        const int height = static_cast<int>(m_video->doubleValue(QStringLiteral("video-params/h")));
        parts << (width > 0 && height > 0
                      ? QStringLiteral("%1 %2x%3").arg(videoCodec).arg(width).arg(height)
                      : videoCodec);
    }

    const QString audioCodec = m_video->stringValue(QStringLiteral("audio-codec-name"));
    if (!audioCodec.isEmpty())
        parts << audioCodec;

    if (!videoCodec.isEmpty() && !m_hwdecCurrent.isEmpty())
        parts << QStringLiteral("hwdec: %1").arg(m_hwdecCurrent);

    if (std::abs(m_speed - 1.0) > 0.001)
        parts << QStringLiteral("%1x").arg(m_speed, 0, 'g', 3);

    m_infoLabel->setText(parts.join(QStringLiteral("  |  ")));
}

void MainWindow::toggleFullscreen()
{
    if (!isFullScreen()) {
        m_wasMaximized = isMaximized();
        // The playlist and chapter list share a tab bar, so remembering only whether
        // each is visible would lose which tab was in front.
        m_dockState = saveState();
        menuBar()->hide();
        statusBar()->hide();
        m_playlistDock->hide();
        m_chapterDock->hide();
        showFullScreen();
        onCursorActivity();
    } else {
        m_hideTimer->stop();
        m_video->unsetCursor();
        menuBar()->show();
        statusBar()->show();
        m_controls->show();
        if (!m_dockState.isEmpty())
            restoreState(m_dockState);
        if (m_wasMaximized)
            showMaximized();
        else
            showNormal();
    }
}

void MainWindow::adjustVolume(int delta)
{
    m_video->command({"add", "volume", QString::number(delta)});
}

void MainWindow::setSpeed(double speed)
{
    speed = std::clamp(speed, 0.25, 4.0);
    m_video->setValue(QStringLiteral("speed"), QString::number(speed, 'f', 2));
}

void MainWindow::applyHwdec()
{
    m_video->setValue(QStringLiteral("hwdec"), m_hwdecMode);
}

void MainWindow::selectHwdecAction()
{
    QAction *match = nullptr;
    for (QAction *action : m_hwdecGroup->actions()) {
        if (action->data().toString() == m_hwdecMode)
            match = action;
    }
    if (!match) {
        // An unknown saved value falls back to automatic selection.
        m_hwdecMode = QStringLiteral("auto-safe");
        match = m_hwdecGroup->actions().value(0);
    }
    if (match)
        match->setChecked(true);
}

void MainWindow::openPaths(const QStringList &paths, bool append)
{
    QStringList targets;
    for (const QString &path : paths) {
        const QString target = toTarget(path);
        if (!target.isEmpty())
            targets << target;
    }
    if (targets.isEmpty())
        return;
    if (m_shuffle && openShuffled(targets, append))
        return;

    bool first = !append;
    for (const QString &target : targets) {
        m_video->command({"loadfile", target, first ? "replace" : "append-play"});
        first = false;
    }
}

void MainWindow::handleLaunch(const QStringList &targets, bool enqueue, bool shuffle)
{
    if (shuffle)
        setShuffle(true);
    if (!targets.isEmpty())
        openPaths(targets, enqueue);
}

void MainWindow::bringToFront(const QString &activationToken)
{
    if (isMinimized())
        showNormal();
    show();
    raise();
    // The compositor sees the launcher's token first. Qt's own request follows, and
    // is all there is when the launch had no token or the compositor has no
    // xdg-activation.
    if (WaylandBridge *wayland = WaylandBridge::instance(); wayland && !activationToken.isEmpty()) {
        wayland->attach(windowHandle());
        wayland->activate(activationToken);
    }
    activateWindow();
}

// The Wayland surface exists once the window is shown. The bridge needs it for the
// idle inhibitor and for activation.
void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (WaylandBridge *wayland = WaylandBridge::instance())
        wayland->attach(windowHandle());
}

// The playlist side of Shuffle. Returns false for a single replacing target, which
// the caller loads as usual: mpv's shuffle option, which setShuffle() turns on,
// shuffles a folder or playlist file as it expands it, and one file has no order.
// The commands run in step with the property reads, because the entries added
// here have to be counted before they can be placed.
bool MainWindow::openShuffled(const QStringList &targets, bool append)
{
    const int before = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));

    if (!append || before == 0) {
        if (targets.size() == 1)
            return false;
        // Clearing first leaves mpv idle, so the new list is complete and shuffled
        // before the first entry starts, and that entry is a random one.
        m_video->commandSync({"stop"});
        for (const QString &target : targets)
            m_video->commandSync({"loadfile", target, "append"});
        m_video->commandSync({"playlist-shuffle"});
        m_video->commandSync({"playlist-play-index", "0"});
        m_shuffleClean = m_loopPlaylist == QLatin1String("no");
        rebuildPlaylist();
        return true;
    }

    // Added to a list that exists: each new entry goes to a random place after the
    // one playing, so the additions join the random order.
    for (const QString &target : targets)
        m_video->commandSync({"loadfile", target, "append-play"});
    scatterAfterCurrent(before);
    // mpv cannot tell where entries added after a shuffle belong when undoing it.
    m_shuffleClean = false;
    rebuildPlaylist();
    return true;
}

// True while a picture that moves is on show: a selected video track that is not
// cover art or a still image. Audio files with a cover are not video, and a screen
// that blanks while music plays is what most people want.
bool MainWindow::hasMovingVideo() const
{
    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("track-list/count"), 0));
    for (int i = 0; i < count; ++i) {
        const QString base = QStringLiteral("track-list/%1/").arg(i);
        if (m_video->stringValue(base + QStringLiteral("type")) != QLatin1String("video")
            || m_video->stringValue(base + QStringLiteral("selected")) != QLatin1String("yes"))
            continue;
        if (m_video->stringValue(base + QStringLiteral("albumart")) == QLatin1String("yes")
            || m_video->stringValue(base + QStringLiteral("image")) == QLatin1String("yes"))
            continue;
        return true;
    }
    return false;
}

void MainWindow::updateInhibition()
{
    if (!m_inhibitor)
        return;
    m_inhibitor->setActive(m_keepAwake && !m_idle && !m_paused && hasMovingVideo());
}

void MainWindow::setKeepAwake(bool on)
{
    {
        const QSignalBlocker blocker(m_keepAwakeAction);
        m_keepAwakeAction->setChecked(on);
    }
    m_keepAwake = on;
    updateInhibition();
}

void MainWindow::setShuffle(bool on)
{
    {
        const QSignalBlocker blocker(m_shuffleAction);
        m_shuffleAction->setChecked(on);
    }
    if (on == m_shuffle)
        return;
    m_shuffle = on;

    // The option makes mpv shuffle folders and playlist files that load later, and
    // shuffle again when a repeating playlist wraps around.
    m_video->setValue(QStringLiteral("shuffle"), on ? QStringLiteral("yes") : QStringLiteral("no"));
    if (on) {
        shufflePlaylist();
        m_shuffleClean = m_loopPlaylist == QLatin1String("no");
        notify(tr("Shuffle on"));
    } else {
        if (m_shuffleClean) {
            m_video->commandSync({"playlist-unshuffle"});
            rebuildPlaylist();
        }
        m_shuffleClean = false;
        notify(tr("Shuffle off"));
    }
#ifndef Q_OS_WIN
    if (m_mpris)
        m_mpris->setShuffleState(on);
#endif
}

// Shuffles every entry and puts the one that is playing first, so the rest of the
// list is what comes next, and the entries already played are in it too.
void MainWindow::shufflePlaylist()
{
    m_video->commandSync({"playlist-shuffle"});
    const int current = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    if (current > 0)
        m_video->commandSync({"playlist-move", QString::number(current), QStringLiteral("0")});
    rebuildPlaylist();
}

void MainWindow::scatterAfterCurrent(int firstNew)
{
    const int current = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    const int after = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    for (int index = std::max(firstNew, current + 1); index < after; ++index) {
        const int place = QRandomGenerator::global()->bounded(current + 1, index + 1);
        if (place != index)
            m_video->commandSync({"playlist-move", QString::number(index), QString::number(place)});
    }
}

// Moves rows to the gap `slot`, both counted in the list as it is. The commands run
// in step, and the panel is rebuilt from mpv afterwards, with the moved rows selected.
void MainWindow::movePlaylistRows(const QList<int> &rows, int slot)
{
    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    const PlaylistMoves::Plan plan = PlaylistMoves::plan(count, rows, slot);
    for (const PlaylistMoves::Move &move : plan.moves) {
        m_video->commandSync(
            {"playlist-move", QString::number(move.from), QString::number(move.to)});
    }
    // The order was set by hand, so it is not the shuffle that Shuffle off could undo.
    if (m_shuffle && !plan.moves.isEmpty())
        m_shuffleClean = false;
    m_playlistPos = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    rebuildPlaylist();
    m_playlist->selectRows(plan.firstRow, plan.rowCount);
}

// Alt+Up and Alt+Down, and the menu. The selected rows go one place up or down,
// and rows that were apart come together at the place they move to.
void MainWindow::moveSelectedRows(int delta)
{
    const QList<int> rows = m_playlist->selectedRows();
    if (rows.isEmpty())
        return;
    if (delta < 0) {
        if (rows.first() > 0)
            movePlaylistRows(rows, rows.first() - 1);
    } else if (rows.last() < m_playlist->count() - 1) {
        movePlaylistRows(rows, rows.last() + 2);
    }
}

void MainWindow::removePlaylistRows(const QList<int> &rows)
{
    if (rows.isEmpty())
        return;
    QList<int> descending = rows;
    std::sort(descending.begin(), descending.end(), std::greater<int>());
    descending.erase(std::unique(descending.begin(), descending.end()), descending.end());
    // From the bottom up, so the numbers of the rows still to remove stay right.
    for (const int row : std::as_const(descending))
        m_video->commandSync({"playlist-remove", QString::number(row)});

    m_playlistPos = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    rebuildPlaylist();
    if (m_playlist->count() > 0)
        m_playlist->selectRows(std::min(descending.last(), m_playlist->count() - 1), 1);
}

// Files dropped on the panel go in at the gap they were dropped on.
void MainWindow::insertAtSlot(const QStringList &paths, int slot)
{
    QStringList targets;
    for (const QString &path : paths) {
        const QString target = toTarget(path);
        if (!target.isEmpty())
            targets << target;
    }
    if (targets.isEmpty())
        return;

    const int before = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    if (before == 0) {
        openPaths(targets, false);
        return;
    }
    for (const QString &target : targets)
        m_video->commandSync({"loadfile", target, "append-play"});
    const int added = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0)) - before;
    slot = std::clamp(slot, 0, before);
    for (int i = 0; i < added; ++i) {
        if (slot + i != before + i) {
            m_video->commandSync(
                {"playlist-move", QString::number(before + i), QString::number(slot + i)});
        }
    }
    // mpv cannot tell where entries added after a shuffle belong when undoing it.
    if (m_shuffle)
        m_shuffleClean = false;
    m_playlistPos = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    rebuildPlaylist();
    m_playlist->selectRows(slot, added);
}

void MainWindow::showPlaylistMenu(const QPoint &viewportPosition)
{
    QListWidgetItem *item = m_playlist->itemAt(viewportPosition);
    if (item && !item->isSelected()) {
        m_playlist->clearSelection();
        item->setSelected(true);
        m_playlist->setCurrentItem(item, QItemSelectionModel::NoUpdate);
    }
    const QList<int> rows = m_playlist->selectedRows();
    const int count = m_playlist->count();
    const auto canMove = [&](int slot) {
        return !rows.isEmpty() && !PlaylistMoves::plan(count, rows, slot).moves.isEmpty();
    };

    QMenu menu(this);
    QAction *play = menu.addAction(tr("&Play"));
    play->setEnabled(rows.size() == 1);
    menu.addSeparator();
    QAction *up = menu.addAction(tr("Move &Up\tAlt+Up"));
    up->setEnabled(!rows.isEmpty() && rows.first() > 0);
    QAction *down = menu.addAction(tr("Move &Down\tAlt+Down"));
    down->setEnabled(!rows.isEmpty() && rows.last() < count - 1);
    QAction *top = menu.addAction(tr("Move to &Top"));
    top->setEnabled(canMove(0));
    QAction *bottom = menu.addAction(tr("Move to &Bottom"));
    bottom->setEnabled(canMove(count));
    menu.addSeparator();
    QAction *remove = menu.addAction(tr("&Remove\tDel"));
    remove->setEnabled(!rows.isEmpty());
    menu.addSeparator();
    QAction *save = menu.addAction(tr("&Save Playlist As..."));
    save->setEnabled(count > 0);

    const QAction *chosen = menu.exec(m_playlist->viewport()->mapToGlobal(viewportPosition));
    if (!chosen)
        return;
    if (chosen == play)
        m_video->setValue(QStringLiteral("playlist-pos"), QString::number(rows.first()));
    else if (chosen == up)
        moveSelectedRows(-1);
    else if (chosen == down)
        moveSelectedRows(1);
    else if (chosen == top)
        movePlaylistRows(rows, 0);
    else if (chosen == bottom)
        movePlaylistRows(rows, count);
    else if (chosen == remove)
        removePlaylistRows(rows);
    else if (chosen == save)
        savePlaylist();
}

void MainWindow::savePlaylist()
{
    QList<PlaylistFile::Entry> entries;
    const int count = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    // mpv gives the entry that plays the title from the file's own tags, which the
    // file supplies again whenever it is played, so only other titles are written.
    const QString playingTag = m_video->stringValue(QStringLiteral("metadata/by-key/title"));
    const int playing = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1));
    for (int i = 0; i < count; ++i) {
        const QString base = QStringLiteral("playlist/%1/").arg(i);
        const QString location = m_video->stringValue(base + QStringLiteral("filename"));
        QString title = m_video->stringValue(base + QStringLiteral("title"));
        if (i == playing && title == playingTag)
            title.clear();
        if (!location.isEmpty())
            entries.append(PlaylistFile::Entry{location, title});
    }
    if (entries.isEmpty()) {
        statusBar()->showMessage(tr("The playlist is empty, so there is nothing to save."), 6000);
        return;
    }

    const QString folder = PlaylistFile::savedDirectory();
    QDir().mkpath(folder);
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save Playlist"), folder + QStringLiteral("/playlist.m3u8"),
        tr("Playlists (*.m3u8 *.m3u);;All files (*)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".m3u8");
        // The dialog asked about replacing the name as typed, not this one.
        if (QFileInfo::exists(path)
            && QMessageBox::question(this, tr("Save Playlist"),
                                     tr("%1 exists already. Replace it?").arg(QDir::toNativeSeparators(path)))
                   != QMessageBox::Yes)
            return;
    }

    QString error;
    int skipped = 0;
    if (!PlaylistFile::save(path, entries, &error, &skipped)) {
        QMessageBox::warning(this, tr("Save Playlist"),
                             tr("The playlist could not be saved to %1.\n\n%2")
                                 .arg(QDir::toNativeSeparators(path), error));
        return;
    }
    QString message = tr("Saved %1").arg(QFileInfo(path).fileName());
    if (skipped > 0)
        message += tr(" (%n entry or entries could not be written because of their names)", nullptr, skipped);
    notify(message);
}

void MainWindow::chooseAndOpenPlaylist(bool append)
{
    // Spool's own folder when it has playlists in it, otherwise where the last file came from.
    const QString start = PlaylistFile::savedPlaylists().isEmpty() ? m_lastDir : PlaylistFile::savedDirectory();
    const QString file = QFileDialog::getOpenFileName(
        this, append ? tr("Add Playlist File to Playlist") : tr("Open Playlist File"), start,
        tr("Playlists (*.m3u8 *.m3u *.pls);;All files (*)"));
    if (file.isEmpty())
        return;
    openPlaylistFile(file, append);
}

// mpv reads the file. Entries with a relative path are looked up from the folder of
// the playlist, and a title in the file becomes the entry's name.
void MainWindow::openPlaylistFile(const QString &path, bool append)
{
    const int before = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0));
    const bool replace = !append || before == 0;
    if (!m_video->commandSync({"loadlist", QFileInfo(path).absoluteFilePath(), replace ? "replace" : "append"})) {
        QMessageBox::warning(this, tr("Open Playlist"),
                             tr("%1 could not be read as a playlist.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (m_shuffle) {
        // With Shuffle on, mpv shuffled the entries it read, and remembered the order
        // before that when they replaced the list. Entries added to a list are placed
        // among the ones to come, like any other file added while Shuffle is on.
        if (replace) {
            m_shuffleClean = m_loopPlaylist == QLatin1String("no");
        } else {
            scatterAfterCurrent(before);
            m_shuffleClean = false;
        }
    }
    rebuildPlaylist();
    if (replace && m_playlist->count() == 0)
        statusBar()->showMessage(tr("%1 has no entries.").arg(QFileInfo(path).fileName()), 8000);
}

void MainWindow::rebuildSavedPlaylistsMenu()
{
    qDeleteAll(m_savedPlaylistActions);
    m_savedPlaylistActions.clear();

    const QStringList playlists = PlaylistFile::savedPlaylists();
    for (const QString &path : playlists) {
        QString name = QFileInfo(path).completeBaseName();
        name.replace(QLatin1Char('&'), QStringLiteral("&&")); // an ampersand is a menu shortcut marker
        auto *action = new QAction(name, m_playlistsMenu);
        action->setToolTip(QDir::toNativeSeparators(path));
        connect(action, &QAction::triggered, this, [this, path] { openPlaylistFile(path, false); });
        m_playlistsMenu->insertAction(m_playlistFolderAction, action);
        m_savedPlaylistActions << action;
    }
    if (playlists.isEmpty()) {
        auto *none = new QAction(tr("(No saved playlists)"), m_playlistsMenu);
        none->setEnabled(false);
        m_playlistsMenu->insertAction(m_playlistFolderAction, none);
        m_savedPlaylistActions << none;
    }
    QAction *separator = new QAction(m_playlistsMenu);
    separator->setSeparator(true);
    m_playlistsMenu->insertAction(m_playlistFolderAction, separator);
    m_savedPlaylistActions << separator;
}

void MainWindow::openPlaylistFolder()
{
    const QString folder = PlaylistFile::savedDirectory();
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

// Called for every file that loads. Looks for a saved position, and goes there.
// `seek` is false when the setting is turned on during playback, which starts
// keeping positions from now on and does not move the picture.
void MainWindow::beginResume(bool seek)
{
    m_resumeKey.clear();
    m_resumeSize = 0;
    m_resumePosition = 0.0;
    m_resumeDuration = 0.0;
    if (!m_resumeEnabled)
        return;

    m_resumeKey = ResumeStore::keyFor(m_video->stringValue(QStringLiteral("path")), &m_resumeSize);
    if (m_resumeKey.isEmpty())
        return;
    m_resumeDuration = m_video->doubleValue(QStringLiteral("duration"), 0.0);
    if (!seek) {
        m_resumePosition = m_video->doubleValue(QStringLiteral("time-pos"), 0.0);
        return;
    }

    const double position = m_resume.resumePosition(m_resumeKey, m_resumeSize, m_resumeDuration);
    if (position < 0.0)
        return;
    m_resumePosition = position;
    m_video->command({"seek", QString::number(position, 'f', 3), "absolute+exact"});
    // The saved value can sit a hair below a whole second, which would read as 4:59 for 5:00.
    const QString where = formatTime(std::floor(position + 0.5));
    notify(tr("Resumed at %1. Ctrl+Home starts over.").arg(where), tr("Resumed at %1").arg(where));
}

// A file stopped. Reaching the end clears its position, and Stop, Next, a new file,
// and quitting keep it. A failure to play says nothing about the position.
void MainWindow::endResume(const QString &reason)
{
    if (!m_resumeKey.isEmpty()) {
        if (reason == QLatin1String("eof"))
            m_resume.forget(m_resumeKey);
        else if (reason == QLatin1String("stop") || reason == QLatin1String("quit"))
            m_resume.remember(m_resumeKey, m_resumeSize, m_resumePosition, m_resumeDuration);
        m_resume.flush();
    }
    m_resumeKey.clear();
}

// While a file plays, and when the window closes: the position now.
void MainWindow::rememberPosition()
{
    if (m_resumeKey.isEmpty() || m_idle)
        return;
    const double position = m_video->doubleValue(QStringLiteral("time-pos"), -1.0);
    if (position >= 0.0)
        m_resumePosition = position;
    m_resume.remember(m_resumeKey, m_resumeSize, m_resumePosition, m_resumeDuration);
    m_resume.flush();
}

void MainWindow::setResumeEnabled(bool on)
{
    {
        const QSignalBlocker blocker(m_resumeAction);
        m_resumeAction->setChecked(on);
    }
    if (on == m_resumeEnabled)
        return;
    m_resumeEnabled = on;
    if (on) {
        if (!m_idle)
            beginResume(false);
    } else {
        m_resumeKey.clear();
    }
}

void MainWindow::forgetSavedPositions()
{
    if (m_resume.count() == 0) {
        notify(tr("No positions are saved."));
        return;
    }
    const auto answer = QMessageBox::question(
        this, tr("Forget Saved Positions"),
        m_resume.count() == 1
            ? tr("Forget where you stopped in 1 file? It will start from the beginning.")
            : tr("Forget where you stopped in %1 files? They will start from the beginning.").arg(m_resume.count()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    m_resume.clear();
    m_resume.flush();
    // Playback that is on now would write its position again when it stops.
    m_resumeKey.clear();
    notify(tr("Saved positions forgotten."));
}

void MainWindow::restartFromBeginning()
{
    m_video->command({"seek", "0", "absolute+exact"});
}

void MainWindow::openFiles()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Open Media"), m_lastDir, mediaFilter());
    if (files.isEmpty())
        return;
    m_lastDir = QFileInfo(files.first()).absolutePath();
    openPaths(files, false);
}

void MainWindow::addFiles()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add to Playlist"), m_lastDir, mediaFilter());
    if (files.isEmpty())
        return;
    m_lastDir = QFileInfo(files.first()).absolutePath();
    openPaths(files, true);
}

void MainWindow::openFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Open Folder"), m_lastDir);
    if (folder.isEmpty())
        return;
    m_lastDir = folder;
    openPaths({folder}, false);
}

void MainWindow::openUrl()
{
    bool ok = false;
    const QString url = QInputDialog::getText(
        this, tr("Open URL"),
        tr("Address (HTTP, HTTPS, RTSP, or any other protocol FFmpeg supports):"), QLineEdit::Normal,
        QString(), &ok);
    if (ok && !url.trimmed().isEmpty())
        openPaths({url.trimmed()}, false);
}

void MainWindow::loadSubtitle()
{
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Load Subtitle File"), m_lastDir,
        tr("Subtitles (*.srt *.ass *.ssa *.vtt *.sub *.idx *.sup *.smi *.mks);;All files (*)"));
    if (!file.isEmpty())
        m_video->command({"sub-add", file, "select"});
}

void MainWindow::showCodecDialog(bool hardwareTab)
{
    CodecDialog dialog(this, hardwareTab);
    dialog.exec();
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, tr("About Spool"),
                       tr("<b>Spool %1</b><br>A native media player built on Qt 6 and libmpv.<br><br>%2")
                           .arg(QStringLiteral(SPOOL_VERSION), FFmpegInfo::versionSummary()));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList targets;
    for (const QUrl &url : event->mimeData()->urls())
        targets << (url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!targets.isEmpty()) {
        openPaths(targets, false);
        event->acceptProposedAction();
    }
}

// Up and Down are window-wide volume shortcuts, and Qt hands a shortcut the key
// before the focused widget sees it. That would leave the playlist and the
// chapter list unable to move their selection with the arrow keys. Telling Qt
// the list wants these keys lets it use them; the volume keys work everywhere
// else, and the mouse wheel over the video still changes the volume.
bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride
        && (watched == m_playlist || watched == m_chapterList)) {
        const auto *key = static_cast<QKeyEvent *>(event);
        const bool plain = !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        const int code = key->key();
        if (plain && (code == Qt::Key_Up || code == Qt::Key_Down || code == Qt::Key_Home
                      || code == Qt::Key_End)) {
            event->accept();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    rememberPosition();
    QSettings settings;
    if (!isFullScreen())
        settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("paths/lastDir"), m_lastDir);
    settings.setValue(QStringLiteral("playback/hwdecMode"), m_hwdecMode);
    settings.setValue(QStringLiteral("playback/volume"), m_volume->value());
    settings.setValue(QStringLiteral("playback/keepAwake"), m_keepAwake);
    settings.setValue(QStringLiteral("playback/resume"), m_resumeEnabled);
    QMainWindow::closeEvent(event);
}
