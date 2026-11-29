#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

class MprisPlayerAdaptor;
class MpvWidget;
class QEvent;
class QTimer;
class QWidget;

// Publishes Spool on the D-Bus session bus as an MPRIS 2 media player
// (org.mpris.MediaPlayer2 and org.mpris.MediaPlayer2.Player). Desktop shells,
// media keys, lock screens, KDE Connect, and tools such as playerctl use that to
// show what is playing and to control it.
//
// The service mirrors the state of mpv, so it follows changes made in Spool's own
// window as well as changes made over D-Bus, and it acts on mpv directly. The
// methods below are the ones the two D-Bus adaptors call.
class MprisService : public QObject
{
    Q_OBJECT

public:
    MprisService(MpvWidget *video, QWidget *window, QObject *parent = nullptr);
    ~MprisService() override;

    // Connects to the session bus and claims the player's name. Returns false,
    // leaving Spool to run without MPRIS, when there is no session bus, when the
    // name cannot be taken, or when SPOOL_NO_MPRIS is set.
    bool start();

    // org.mpris.MediaPlayer2
    void raiseWindow();
    void quit();
    bool fullscreen() const;
    void setFullscreen(bool fullscreen);
    QStringList supportedUriSchemes() const;
    QStringList supportedMimeTypes() const;

    // org.mpris.MediaPlayer2.Player
    void next();
    void previous();
    void pause();
    void playPause();
    void stop();
    void play();
    void seek(qlonglong offsetMicroseconds);
    void setPosition(const QString &trackId, qlonglong positionMicroseconds);
    void openUri(const QString &uri);
    // Tells MPRIS clients that Shuffle changed.
    void setShuffleState(bool on);
    QString playbackStatus() const;
    QString loopStatus() const;
    void setLoopStatus(const QString &status);
    bool shuffle() const { return m_shuffle; }
    void requestShuffle(bool on) { emit shuffleRequested(on); }
    double rate() const { return m_speed; }
    void setRate(double rate);
    double volume() const;
    void setVolume(double volume);
    qlonglong position() const;
    QVariantMap metadata() const;
    bool canGoNext() const;
    bool canGoPrevious() const;
    bool canPlay() const;
    bool canPause() const;
    bool canSeek() const;

signals:
    // A client asked to turn Shuffle on or off. The window does it and reports back
    // through setShuffleState().
    void shuffleRequested(bool on);
    // A path or URL that a client asked Spool to play.
    void openRequested(const QString &target);
    void fullscreenRequested(bool fullscreen);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum Dirty : unsigned {
        Status = 1,
        Metadata = 2,
        Volume = 4,
        Rate = 8,
        Loop = 16,
        Capabilities = 32,
        Fullscreen = 64,
        Shuffle = 128,
    };

    void onPropertyChanged(const QString &name, const QVariant &value);
    void readInitialState();
    void readTags();
    void beginTrack();
    void lookupCoverArt(const QString &path, const QString &trackId);
    void markDirty(unsigned what);
    void flushChanges();
    void sendPropertiesChanged(const QString &interface, const QVariantMap &changed);
    bool isIdle() const { return m_idle || m_path.isEmpty(); }

    MpvWidget *m_video;
    QWidget *m_window;
    MprisPlayerAdaptor *m_player = nullptr;
    QTimer *m_flushTimer = nullptr;
    QString m_serviceName;
    unsigned m_dirty = 0;

    // The state of mpv, as far as MPRIS shows it.
    bool m_idle = true;
    bool m_paused = false;
    bool m_seekable = false;
    bool m_muted = false;
    int m_playlistPos = -1;
    int m_playlistCount = 0;
    double m_volume = 100.0; // mpv's scale: 100 is full volume
    double m_speed = 1.0;
    double m_duration = 0.0;
    bool m_shuffle = false;
    QString m_loopFile = QStringLiteral("no");
    QString m_loopPlaylist = QStringLiteral("no");
    QString m_path;
    QString m_mediaTitle;

    // The track on show. A new id for every file, so clients can tell tracks apart.
    quint64 m_trackCounter = 0;
    QString m_trackId;
    bool m_ignoreNextRestart = false; // the restart that comes with a file starting is no seek
    QString m_artUrl;
    QString m_title, m_album;
    QStringList m_artists, m_albumArtists, m_genres;
    int m_trackNumber = 0;
};
