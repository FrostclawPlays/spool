#pragma once

#include "EqualizerDialog.h"
#include "ResumeStore.h"

#include <QByteArray>
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <functional>

class IdleInhibitor;
class MediaKeys;
class MprisService;
class MpvWidget;
class PlaylistView;
class SeekSlider;
class VideoSettingsDialog;
class QAction;
class QActionGroup;
class QDockWidget;
class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QLabel;
class QMenu;
class QSlider;
class QTimer;
class QToolButton;
class QTreeWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    // Plays files or URLs. With append == false the current playlist is replaced.
    void openPaths(const QStringList &paths, bool append);

    // Shuffle puts the playlist in random order. Turning it off restores the order
    // from before, as long as the list was not changed in between.
    void setShuffle(bool on);

    // What to do for a launch of Spool: turn Shuffle on when asked, play or add the
    // files, and bring the window forward when the launch came from another process.
    void handleLaunch(const QStringList &targets, bool enqueue, bool shuffle);

    // Un-minimizes the window and asks the desktop to focus it. On Wayland the
    // compositor decides whether that is allowed, and without a token from the
    // launcher it may only mark the window. A token that came with the launch goes
    // to the compositor first, which is what lets it say yes.
    void bringToFront(const QString &activationToken = QString());

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void buildMenus();
    void connectPlayer();

    QAction *createAction(QMenu *menu, const QString &text, const QList<QKeySequence> &shortcuts,
                          const std::function<void()> &handler);

    void onPropertyChanged(const QString &name, const QVariant &value);
    void onFileLoaded();
    void onPlaybackEnded(bool error, const QString &message);
    void onCursorActivity();
    void hideControlsIfIdle();

    void rebuildTrackMenus();
    void rebuildPlaylist();
    void updatePlaylistHighlight();
    void rebuildChapters();
    void updateChapterState();
    void previousChapter();
    void nextChapter();
    void goToChapter(int index);
    void cycleLoop();
    void clearLoop();
    void setLoopPoints(double a, double b);
    void updateLoopState();
    void takeScreenshot(bool withSubtitles);
    // Captures the frame through Spool's own renderer and writes the PNG. Used
    // when mpv's screenshot command cannot handle the frames, for example NVDEC
    // frames that stay in GPU memory. Returns true when the file was written.
    bool saveScreenshotFromRenderer(const QString &path, bool withSubtitles, const QString &mpvError);
    void announceScreenshotSaved(const QString &path);
    void showToast(const QString &text);
    void openScreenshotFolder();

    enum class Delay { Audio, Subtitle };
    // Moves a delay to an absolute value in seconds. mpv keeps the value for the
    // next file, so Spool resets it per file (announce is false for that reset).
    void setDelay(Delay which, double seconds, bool announce = true);
    void adjustDelay(Delay which, double deltaSeconds);
    void promptDelay(Delay which);
    void updateDelayState();

    void setRepeat(const QString &loopFile, const QString &loopPlaylist);
    bool openShuffled(const QStringList &targets, bool append);
    bool hasMovingVideo() const;
    // Asks the desktop to keep the screen awake exactly while a video is playing.
    void updateInhibition();
    void setKeepAwake(bool on);
    void shufflePlaylist();
    // Puts the entries from `firstNew` on, which were just added at the end, in random
    // places after the entry that is playing.
    void scatterAfterCurrent(int firstNew);

    // The playlist. mpv owns it, and every change goes through mpv's playlist
    // commands. The panel is rebuilt from mpv afterwards, so it shows what mpv has.
    void movePlaylistRows(const QList<int> &rows, int slot);
    void moveSelectedRows(int delta);
    void removePlaylistRows(const QList<int> &rows);
    void insertAtSlot(const QStringList &paths, int slot);
    void showPlaylistMenu(const QPoint &viewportPosition);

    // Saved playlists are M3U8 files. See PlaylistFile.
    void savePlaylist();
    void chooseAndOpenPlaylist(bool append);
    void openPlaylistFile(const QString &path, bool append);
    void rebuildSavedPlaylistsMenu();
    void openPlaylistFolder();

    // Resume position per file. See ResumeStore.
    void beginResume(bool seek);
    void endResume(const QString &reason);
    void rememberPosition();
    void setResumeEnabled(bool on);
    void forgetSavedPositions();
    void restartFromBeginning();
    void showEqualizer();
    void showVideoSettings();
    void onEqualizerChanged(const EqualizerSettings &settings);
    void toggleEqualizer();
    // Installs, replaces, or removes Spool's equalizer filter in mpv's audio
    // filter list, leaving any other filter in that list alone.
    void applyEqualizer();
    void onCommandFinished(quint64 id, bool ok, const QString &error);
    // Shows a message in the status bar. In fullscreen, where the status bar is
    // hidden, mpv draws it over the video instead (osdText when given, which can
    // be shorter than the status bar text).
    void notify(const QString &text, const QString &osdText = QString());
    QString screenshotDirectory() const;
    QString uniqueScreenshotPath(const QString &directory) const;
    void updatePlayButton();
    void updateInfoLabel();

    void toggleFullscreen();
    void adjustVolume(int delta);
    void setSpeed(double speed);
    void applyHwdec();
    void selectHwdecAction();

    void openFiles();
    void addFiles();
    void openFolder();
    void openUrl();
    void loadSubtitle();
    void showCodecDialog(bool hardwareTab = false);
    void showAbout();

    MpvWidget *m_video = nullptr;
    QWidget *m_controls = nullptr;
    SeekSlider *m_seek = nullptr;
    QSlider *m_volume = nullptr;
    QLabel *m_timeLabel = nullptr;
    QLabel *m_durationLabel = nullptr;
    QLabel *m_infoLabel = nullptr;
    QToolButton *m_prevButton = nullptr;
    QToolButton *m_playButton = nullptr;
    QToolButton *m_stopButton = nullptr;
    QToolButton *m_nextButton = nullptr;
    QToolButton *m_muteButton = nullptr;
    QDockWidget *m_playlistDock = nullptr;
    PlaylistView *m_playlist = nullptr;
    QDockWidget *m_chapterDock = nullptr;
    QTreeWidget *m_chapterList = nullptr;
    QLabel *m_chapterLabel = nullptr;
    QLabel *m_loopLabel = nullptr;
    QLabel *m_delayLabel = nullptr;
    QMenu *m_audioMenu = nullptr;
    QMenu *m_subtitleMenu = nullptr;
    QMenu *m_chapterMenu = nullptr;
    QMenu *m_audioDelayMenu = nullptr;
    QMenu *m_subtitleDelayMenu = nullptr;
    QActionGroup *m_repeatGroup = nullptr;
    QAction *m_repeatOffAction = nullptr;
    QAction *m_repeatFileAction = nullptr;
    QAction *m_repeatPlaylistAction = nullptr;
    QAction *m_shuffleAction = nullptr;
    QAction *m_keepAwakeAction = nullptr;
    QAction *m_resumeAction = nullptr;
    QMenu *m_playlistsMenu = nullptr;
    QAction *m_playlistFolderAction = nullptr; // the saved playlists are listed above it
    QList<QAction *> m_savedPlaylistActions;
    QAction *m_equalizerAction = nullptr;
    QAction *m_equalizerToggleAction = nullptr;
    QAction *m_playPauseAction = nullptr;
    QAction *m_prevChapterAction = nullptr;
    QAction *m_nextChapterAction = nullptr;
    QAction *m_loopAction = nullptr;
    QAction *m_clearLoopAction = nullptr;
    QList<QAction *> m_chapterMenuActions; // rebuilt with every chapter list
    struct PendingScreenshot
    {
        QString path;
        bool withSubtitles = true;
    };
    QHash<quint64, PendingScreenshot> m_pendingScreenshots; // by mpv command id
    QLabel *m_toast = nullptr; // short message drawn over the video in fullscreen
    QTimer *m_toastTimer = nullptr;
    // The hardware decoder for which mpv's screenshot command failed and the
    // renderer capture worked. While it stays in use, screenshots go straight to
    // the renderer instead of failing first.
    QString m_renderCaptureHwdec;
    QActionGroup *m_hwdecGroup = nullptr;
    QTimer *m_hideTimer = nullptr;
    QTimer *m_trackTimer = nullptr;
    QTimer *m_chapterTimer = nullptr;
    QTimer *m_equalizerTimer = nullptr; // waits for slider movement to settle

    EqualizerSettings m_equalizer;
    EqualizerDialog *m_equalizerDialog = nullptr;
    VideoSettingsDialog *m_videoSettingsDialog = nullptr;
    QString m_equalizerGraph;          // the chain currently installed in mpv, empty for none
    int m_sampleRate = 0;              // of the audio being played, 0 until known
    quint64 m_equalizerCommandId = 0;  // the pending "af add", to report a failure

#ifdef Q_OS_WIN
    MediaKeys *m_mediaKeys = nullptr; // holds the keyboard's media keys while a file is open
#else
    MprisService *m_mpris = nullptr; // null until started, and when there is no session bus
#endif
    QString m_loopFile = QStringLiteral("no");     // mpv's loop-file and loop-playlist
    QString m_loopPlaylist = QStringLiteral("no");
    IdleInhibitor *m_inhibitor = nullptr;
    bool m_keepAwake = true;
    bool m_shuffle = false;
    // True while mpv can still undo the shuffle, which it does by remembering the
    // order of one shuffle. Adding to the list or a repeat wrap-around ends that.
    bool m_shuffleClean = false;

    ResumeStore m_resume;
    bool m_resumeEnabled = true;
    QTimer *m_resumeTimer = nullptr;
    // The file being tracked: empty when it is not one Spool keeps positions for.
    QString m_resumeKey;
    qint64 m_resumeSize = 0;
    double m_resumePosition = 0.0;
    double m_resumeDuration = 0.0;

    double m_audioDelay = 0.0; // seconds, positive plays the audio later
    double m_subtitleDelay = 0.0; // seconds, positive shows the subtitles later

    QVector<double> m_chapterTimes; // seconds, one per chapter
    QStringList m_chapterTitles;

    double m_loopA = -1.0; // A-B loop points in seconds, negative when not set
    double m_loopB = -1.0;

    bool m_paused = false;
    bool m_idle = true;
    bool m_wasMaximized = false;
    QByteArray m_dockState; // docks as they were before fullscreen: visibility and active tab
    double m_speed = 1.0;
    int m_playlistPos = -1;
    int m_chapter = -1; // current chapter, or -1 before the first one or with none
    QString m_hwdecCurrent;
    QString m_hwdecMode;
    QString m_lastDir;
};
