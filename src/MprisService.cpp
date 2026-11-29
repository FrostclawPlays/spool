#include "MprisService.h"

#include "CoverArt.h"
#include "MpvWidget.h"

#include <QCoreApplication>
#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace {

const char *const kObjectPath = "/org/mpris/MediaPlayer2";
const char *const kRootInterface = "org.mpris.MediaPlayer2";
const char *const kPlayerInterface = "org.mpris.MediaPlayer2.Player";
const char *const kNoTrack = "/org/mpris/MediaPlayer2/TrackList/NoTrack";

// Spool's range, as in the speed menu.
constexpr double kMinimumRate = 0.25;
constexpr double kMaximumRate = 4.0;

// mpv's volume goes to 130, which is 1.3 in MPRIS terms.
constexpr double kMaximumVolume = 130.0;

// Property changes that arrive together leave as one PropertiesChanged signal.
constexpr int kFlushDelayMs = 30;

// True when a session bus is there to connect to. Asking Qt to connect without
// one can make libdbus try to start a bus of its own.
bool sessionBusExists()
{
    if (!qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS"))
        return true;
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return !runtime.isEmpty() && QFileInfo::exists(runtime + QStringLiteral("/bus"));
}

// A file path or URL as an MPRIS URL: file:///... for a local file.
QString urlFor(const QString &path)
{
    if (path.contains(QStringLiteral("://")))
        return path;
    return QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString(QUrl::FullyEncoded);
}

bool isLocalFile(const QString &path)
{
    return !path.isEmpty() && !path.contains(QStringLiteral("://"));
}

// "3/12" and "3" both mean track 3.
int leadingNumber(const QString &text)
{
    return text.section(QLatin1Char('/'), 0, 0).trimmed().toInt();
}

} // namespace

// The two adaptors only forward to MprisService. Qt publishes their Q_PROPERTYs,
// slots, and signals as the D-Bus interfaces named in Q_CLASSINFO, and answers the
// org.freedesktop.DBus.Properties calls for them.

class MprisRootAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ canQuit)
    Q_PROPERTY(bool CanRaise READ canRaise)
    Q_PROPERTY(bool CanSetFullscreen READ canSetFullscreen)
    Q_PROPERTY(bool Fullscreen READ fullscreen WRITE setFullscreen)
    Q_PROPERTY(bool HasTrackList READ hasTrackList)
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
    Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes)
    Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes)

public:
    explicit MprisRootAdaptor(MprisService *service)
        : QDBusAbstractAdaptor(service)
        , m_service(service)
    {
    }

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool canSetFullscreen() const { return true; }
    bool fullscreen() const { return m_service->fullscreen(); }
    void setFullscreen(bool on) { m_service->setFullscreen(on); }
    bool hasTrackList() const { return false; }
    QString identity() const { return QStringLiteral("Spool"); }
    // The name of spool.desktop without its extension. Shells look the icon and
    // the proper name up there.
    QString desktopEntry() const { return QStringLiteral("spool"); }
    QStringList supportedUriSchemes() const { return m_service->supportedUriSchemes(); }
    QStringList supportedMimeTypes() const { return m_service->supportedMimeTypes(); }

public slots:
    void Raise() { m_service->raiseWindow(); }
    void Quit() { m_service->quit(); }

private:
    MprisService *m_service;
};

class MprisPlayerAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(double Rate READ rate WRITE setRate)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double MinimumRate READ minimumRate)
    Q_PROPERTY(double MaximumRate READ maximumRate)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPause)
    Q_PROPERTY(bool CanSeek READ canSeek)
    Q_PROPERTY(bool CanControl READ canControl)

public:
    explicit MprisPlayerAdaptor(MprisService *service)
        : QDBusAbstractAdaptor(service)
        , m_service(service)
    {
    }

    QString playbackStatus() const { return m_service->playbackStatus(); }
    QString loopStatus() const { return m_service->loopStatus(); }
    void setLoopStatus(const QString &status) { m_service->setLoopStatus(status); }
    double rate() const { return m_service->rate(); }
    void setRate(double rate) { m_service->setRate(rate); }
    bool shuffle() const { return m_service->shuffle(); }
    void setShuffle(bool on) { m_service->requestShuffle(on); }
    QVariantMap metadata() const { return m_service->metadata(); }
    double volume() const { return m_service->volume(); }
    void setVolume(double volume) { m_service->setVolume(volume); }
    qlonglong position() const { return m_service->position(); }
    double minimumRate() const { return kMinimumRate; }
    double maximumRate() const { return kMaximumRate; }
    bool canGoNext() const { return m_service->canGoNext(); }
    bool canGoPrevious() const { return m_service->canGoPrevious(); }
    bool canPlay() const { return m_service->canPlay(); }
    bool canPause() const { return m_service->canPause(); }
    bool canSeek() const { return m_service->canSeek(); }
    bool canControl() const { return true; }

public slots:
    void Next() { m_service->next(); }
    void Previous() { m_service->previous(); }
    void Pause() { m_service->pause(); }
    void PlayPause() { m_service->playPause(); }
    void Stop() { m_service->stop(); }
    void Play() { m_service->play(); }
    void Seek(qlonglong offset) { m_service->seek(offset); }
    void SetPosition(const QDBusObjectPath &trackId, qlonglong position)
    {
        m_service->setPosition(trackId.path(), position);
    }
    void OpenUri(const QString &uri) { m_service->openUri(uri); }

signals:
    void Seeked(qlonglong Position);

private:
    MprisService *m_service;
};

MprisService::MprisService(MpvWidget *video, QWidget *window, QObject *parent)
    : QObject(parent)
    , m_video(video)
    , m_window(window)
{
    m_flushTimer = new QTimer(this);
    m_flushTimer->setSingleShot(true);
    m_flushTimer->setInterval(kFlushDelayMs);
    connect(m_flushTimer, &QTimer::timeout, this, &MprisService::flushChanges);
}

MprisService::~MprisService()
{
    // A cover art lookup that is still running reports back to this object.
    QThreadPool::globalInstance()->waitForDone(3000);
}

bool MprisService::start()
{
    if (qEnvironmentVariableIsSet("SPOOL_NO_MPRIS") || !sessionBusExists())
        return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;

    new MprisRootAdaptor(this);
    m_player = new MprisPlayerAdaptor(this);
    if (!bus.registerObject(QLatin1String(kObjectPath), this, QDBusConnection::ExportAdaptors))
        return false;

    // A second Spool takes a name with its process id, as the MPRIS specification asks.
    m_serviceName = QStringLiteral("org.mpris.MediaPlayer2.spool");
    if (!bus.registerService(m_serviceName)) {
        m_serviceName += QStringLiteral(".instance%1").arg(QCoreApplication::applicationPid());
        if (!bus.registerService(m_serviceName)) {
            bus.unregisterObject(QLatin1String(kObjectPath));
            m_serviceName.clear();
            return false;
        }
    }

    connect(m_video, &MpvWidget::propertyChanged, this, &MprisService::onPropertyChanged);
    // mpv reports a restart when a file starts playing, which is no seek. That restart
    // always follows the file-loaded event. The path property can arrive after it,
    // so the path is not a reliable place to tell the two apart.
    connect(m_video, &MpvWidget::fileLoaded, this, [this] { m_ignoreNextRestart = true; });
    connect(m_video, &MpvWidget::playbackRestarted, this, [this] {
        if (m_ignoreNextRestart) {
            m_ignoreNextRestart = false;
            return;
        }
        if (!isIdle())
            emit m_player->Seeked(position());
    });
    m_window->installEventFilter(this); // for window state changes, which include fullscreen

    // Most of these are already observed by the window. Observing a name twice is
    // harmless, so this list does not depend on what the window does.
    using Format = MpvWidget::Format;
    m_video->observe(QStringLiteral("pause"), Format::Flag);
    m_video->observe(QStringLiteral("idle-active"), Format::Flag);
    m_video->observe(QStringLiteral("seekable"), Format::Flag);
    m_video->observe(QStringLiteral("mute"), Format::Flag);
    m_video->observe(QStringLiteral("volume"), Format::Double);
    m_video->observe(QStringLiteral("speed"), Format::Double);
    m_video->observe(QStringLiteral("duration"), Format::Double);
    m_video->observe(QStringLiteral("playlist-pos"), Format::Int);
    m_video->observe(QStringLiteral("playlist-count"), Format::Int);
    m_video->observe(QStringLiteral("loop-file"), Format::String);
    m_video->observe(QStringLiteral("loop-playlist"), Format::String);
    m_video->observe(QStringLiteral("path"), Format::String);
    m_video->observe(QStringLiteral("media-title"), Format::String);
    m_video->observe(QStringLiteral("metadata"), Format::None);

    readInitialState();
    return true;
}

// Observed properties only announce changes from now on, and ones that were already
// observed before this service started will not announce their current value.
void MprisService::readInitialState()
{
    m_idle = m_video->stringValue(QStringLiteral("idle-active")) != QLatin1String("no");
    m_paused = m_video->stringValue(QStringLiteral("pause")) == QLatin1String("yes");
    m_seekable = m_video->stringValue(QStringLiteral("seekable")) == QLatin1String("yes");
    m_muted = m_video->stringValue(QStringLiteral("mute")) == QLatin1String("yes");
    m_volume = m_video->doubleValue(QStringLiteral("volume"), 100.0);
    m_speed = m_video->doubleValue(QStringLiteral("speed"), 1.0);
    m_duration = m_video->doubleValue(QStringLiteral("duration"), 0.0);
    m_playlistPos = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-pos"), -1.0));
    m_playlistCount = static_cast<int>(m_video->doubleValue(QStringLiteral("playlist-count"), 0.0));
    const QString loopFile = m_video->stringValue(QStringLiteral("loop-file"));
    const QString loopPlaylist = m_video->stringValue(QStringLiteral("loop-playlist"));
    m_loopFile = loopFile.isEmpty() ? QStringLiteral("no") : loopFile;
    m_loopPlaylist = loopPlaylist.isEmpty() ? QStringLiteral("no") : loopPlaylist;
    m_mediaTitle = m_video->stringValue(QStringLiteral("media-title"));
    const QString path = m_video->stringValue(QStringLiteral("path"));
    if (!path.isEmpty()) {
        m_path = path;
        beginTrack();
    }
}

void MprisService::onPropertyChanged(const QString &name, const QVariant &value)
{
    if (name == QLatin1String("pause")) {
        m_paused = value.toBool();
        markDirty(Status);
    } else if (name == QLatin1String("idle-active")) {
        m_idle = value.toBool();
        markDirty(Status | Metadata | Capabilities);
    } else if (name == QLatin1String("seekable")) {
        m_seekable = value.toBool();
        markDirty(Capabilities);
    } else if (name == QLatin1String("mute")) {
        m_muted = value.toBool();
        markDirty(Volume);
    } else if (name == QLatin1String("volume")) {
        m_volume = value.isValid() ? value.toDouble() : 100.0;
        markDirty(Volume);
    } else if (name == QLatin1String("speed")) {
        m_speed = value.isValid() ? value.toDouble() : 1.0;
        markDirty(Rate);
    } else if (name == QLatin1String("duration")) {
        m_duration = value.isValid() ? value.toDouble() : 0.0;
        markDirty(Metadata);
    } else if (name == QLatin1String("playlist-pos")) {
        m_playlistPos = value.isValid() ? value.toInt() : -1;
        markDirty(Capabilities);
    } else if (name == QLatin1String("playlist-count")) {
        m_playlistCount = value.isValid() ? value.toInt() : 0;
        markDirty(Capabilities);
    } else if (name == QLatin1String("loop-file")) {
        m_loopFile = value.isValid() ? value.toString() : QStringLiteral("no");
        markDirty(Loop | Capabilities);
    } else if (name == QLatin1String("loop-playlist")) {
        m_loopPlaylist = value.isValid() ? value.toString() : QStringLiteral("no");
        markDirty(Loop | Capabilities);
    } else if (name == QLatin1String("path")) {
        const QString path = value.isValid() ? value.toString() : QString();
        if (path != m_path) {
            m_path = path;
            if (!m_path.isEmpty())
                beginTrack();
            markDirty(Metadata | Status | Capabilities);
        }
    } else if (name == QLatin1String("media-title")) {
        m_mediaTitle = value.toString();
        markDirty(Metadata);
    } else if (name == QLatin1String("metadata")) {
        readTags();
        markDirty(Metadata);
    }
}

// A new file started: new track id, tags of the previous one dropped, and a look
// for cover art in the background.
void MprisService::beginTrack()
{
    m_trackId = QStringLiteral("/org/mpris/MediaPlayer2/Track/%1").arg(++m_trackCounter);
    m_artUrl.clear();
    m_duration = m_video->doubleValue(QStringLiteral("duration"), 0.0);
    readTags();
    if (isLocalFile(m_path))
        lookupCoverArt(m_path, m_trackId);
}

void MprisService::readTags()
{
    const auto tag = [this](const char *key) {
        return m_video->stringValue(QStringLiteral("metadata/by-key/") + QLatin1String(key)).trimmed();
    };
    const auto list = [](const QString &text) { return text.isEmpty() ? QStringList() : QStringList{text}; };

    m_title = tag("title");
    m_album = tag("album");
    m_artists = list(tag("artist"));
    // Formats name this tag in different ways, and mpv matches keys exactly.
    QString albumArtist = tag("album_artist");
    if (albumArtist.isEmpty())
        albumArtist = tag("albumartist");
    m_albumArtists = list(albumArtist);
    m_genres = list(tag("genre"));
    m_trackNumber = leadingNumber(tag("track"));
}

void MprisService::lookupCoverArt(const QString &path, const QString &trackId)
{
    QPointer<MprisService> self(this);
    QThreadPool::globalInstance()->start([self, path, trackId] {
        const QString image = CoverArt::find(path);
        if (image.isEmpty() || !self)
            return;
        const QString url = QUrl::fromLocalFile(image).toString(QUrl::FullyEncoded);
        QMetaObject::invokeMethod(
            self.data(),
            [self, url, trackId] {
                // The file may have changed while the lookup ran.
                if (!self || self->m_trackId != trackId || self->m_artUrl == url)
                    return;
                self->m_artUrl = url;
                self->markDirty(Metadata);
            },
            Qt::QueuedConnection);
    });
}

void MprisService::markDirty(unsigned what)
{
    if (!m_player)
        return; // not started
    m_dirty |= what;
    if (!m_flushTimer->isActive())
        m_flushTimer->start();
}

void MprisService::flushChanges()
{
    const unsigned dirty = std::exchange(m_dirty, 0u);

    QVariantMap player;
    if (dirty & Status)
        player.insert(QStringLiteral("PlaybackStatus"), playbackStatus());
    if (dirty & Metadata)
        player.insert(QStringLiteral("Metadata"), metadata());
    if (dirty & Volume)
        player.insert(QStringLiteral("Volume"), volume());
    if (dirty & Rate)
        player.insert(QStringLiteral("Rate"), rate());
    if (dirty & Loop)
        player.insert(QStringLiteral("LoopStatus"), loopStatus());
    if (dirty & Shuffle)
        player.insert(QStringLiteral("Shuffle"), shuffle());
    if (dirty & Capabilities) {
        player.insert(QStringLiteral("CanGoNext"), canGoNext());
        player.insert(QStringLiteral("CanGoPrevious"), canGoPrevious());
        player.insert(QStringLiteral("CanPlay"), canPlay());
        player.insert(QStringLiteral("CanPause"), canPause());
        player.insert(QStringLiteral("CanSeek"), canSeek());
    }
    if (!player.isEmpty())
        sendPropertiesChanged(QLatin1String(kPlayerInterface), player);

    if (dirty & Fullscreen) {
        QVariantMap root;
        root.insert(QStringLiteral("Fullscreen"), fullscreen());
        sendPropertiesChanged(QLatin1String(kRootInterface), root);
    }
}

// Qt answers Get and Set for the adaptors, but does not announce changes by itself.
void MprisService::sendPropertiesChanged(const QString &interface, const QVariantMap &changed)
{
    QDBusMessage signal = QDBusMessage::createSignal(
        QLatin1String(kObjectPath), QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("PropertiesChanged"));
    signal << interface << changed << QStringList();
    QDBusConnection::sessionBus().send(signal);
}

bool MprisService::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::WindowStateChange)
        markDirty(Fullscreen);
    return QObject::eventFilter(watched, event);
}

void MprisService::setShuffleState(bool on)
{
    if (on == m_shuffle)
        return;
    m_shuffle = on;
    markDirty(Shuffle);
}

void MprisService::raiseWindow()
{
    if (m_window->isMinimized())
        m_window->showNormal();
    m_window->show();
    m_window->raise();
    m_window->activateWindow();
}

void MprisService::quit()
{
    // After this call returns, so the reply to the caller can still go out.
    QTimer::singleShot(0, m_window, &QWidget::close);
}

bool MprisService::fullscreen() const
{
    return m_window->isFullScreen();
}

void MprisService::setFullscreen(bool on)
{
    if (on != m_window->isFullScreen())
        emit fullscreenRequested(on);
}

QStringList MprisService::supportedUriSchemes() const
{
    return {QStringLiteral("file"), QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("ftp"),
            QStringLiteral("rtsp"), QStringLiteral("rtmp"), QStringLiteral("mms"),   QStringLiteral("udp"),
            QStringLiteral("rtp"),  QStringLiteral("srt")};
}

// The installed desktop file already lists what Spool opens, so read it from there.
QStringList MprisService::supportedMimeTypes() const
{
    const QString desktopFile =
        QStandardPaths::locate(QStandardPaths::ApplicationsLocation, QStringLiteral("spool.desktop"));
    if (!desktopFile.isEmpty()) {
        // QSettings cannot read this value because its INI parser treats ';' as the
        // start of a comment, so the key is read by hand.
        QFile file(desktopFile);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            bool inEntry = false;
            while (!file.atEnd()) {
                const QString line = QString::fromUtf8(file.readLine()).trimmed();
                if (line.startsWith(QLatin1Char('[')))
                    inEntry = (line == QLatin1String("[Desktop Entry]"));
                else if (inEntry && line.startsWith(QLatin1String("MimeType="))) {
                    const QStringList types = line.mid(9).split(QLatin1Char(';'), Qt::SkipEmptyParts);
                    if (!types.isEmpty())
                        return types;
                }
            }
        }
    }
    // Not installed, as when running from the build folder.
    return {QStringLiteral("video/mp4"),  QStringLiteral("video/x-matroska"), QStringLiteral("video/webm"),
            QStringLiteral("audio/mpeg"), QStringLiteral("audio/flac"),       QStringLiteral("audio/ogg"),
            QStringLiteral("audio/x-wav")};
}

void MprisService::next()
{
    if (canGoNext())
        m_video->command({QStringLiteral("playlist-next")});
}

void MprisService::previous()
{
    if (canGoPrevious())
        m_video->command({QStringLiteral("playlist-prev")});
}

void MprisService::pause()
{
    if (!isIdle())
        m_video->setValue(QStringLiteral("pause"), QStringLiteral("yes"));
}

void MprisService::play()
{
    if (!isIdle()) {
        m_video->setValue(QStringLiteral("pause"), QStringLiteral("no"));
    } else if (m_playlistCount > 0) {
        // A playlist that has played to its end stays in mpv, with no current entry.
        m_video->command({QStringLiteral("playlist-play-index"), QStringLiteral("0")});
    }
}

void MprisService::playPause()
{
    if (isIdle() || m_paused)
        play();
    else
        pause();
}

void MprisService::stop()
{
    m_video->command({QStringLiteral("stop")});
}

void MprisService::seek(qlonglong offsetMicroseconds)
{
    if (!canSeek())
        return;
    m_video->command({QStringLiteral("seek"), QString::number(offsetMicroseconds / 1.0e6, 'f', 6),
                      QStringLiteral("relative")});
}

void MprisService::setPosition(const QString &trackId, qlonglong positionMicroseconds)
{
    // The call is about one track, and a late one must not seek the next track.
    if (!canSeek() || trackId != m_trackId)
        return;
    const double seconds = positionMicroseconds / 1.0e6;
    if (seconds < 0.0 || (m_duration > 0.0 && seconds > m_duration))
        return;
    m_video->command({QStringLiteral("seek"), QString::number(seconds, 'f', 6), QStringLiteral("absolute+exact")});
}

void MprisService::openUri(const QString &uri)
{
    const QUrl url(uri);
    if (!url.isValid() || url.scheme().isEmpty())
        return;
    if (url.isLocalFile()) {
        emit openRequested(url.toLocalFile());
    } else if (supportedUriSchemes().contains(url.scheme().toLower())) {
        emit openRequested(uri);
    }
    // Any other scheme is ignored, as the specification says.
}

QString MprisService::playbackStatus() const
{
    if (isIdle())
        return QStringLiteral("Stopped");
    return m_paused ? QStringLiteral("Paused") : QStringLiteral("Playing");
}

QString MprisService::loopStatus() const
{
    if (m_loopFile != QLatin1String("no"))
        return QStringLiteral("Track");
    if (m_loopPlaylist != QLatin1String("no"))
        return QStringLiteral("Playlist");
    return QStringLiteral("None");
}

void MprisService::setLoopStatus(const QString &status)
{
    if (status == QLatin1String("Track")) {
        m_video->setValue(QStringLiteral("loop-playlist"), QStringLiteral("no"));
        m_video->setValue(QStringLiteral("loop-file"), QStringLiteral("inf"));
    } else if (status == QLatin1String("Playlist")) {
        m_video->setValue(QStringLiteral("loop-file"), QStringLiteral("no"));
        m_video->setValue(QStringLiteral("loop-playlist"), QStringLiteral("inf"));
    } else if (status == QLatin1String("None")) {
        m_video->setValue(QStringLiteral("loop-file"), QStringLiteral("no"));
        m_video->setValue(QStringLiteral("loop-playlist"), QStringLiteral("no"));
    }
}

void MprisService::setRate(double rate)
{
    if (!std::isfinite(rate))
        return;
    m_video->setValue(QStringLiteral("speed"), QString::number(std::clamp(rate, kMinimumRate, kMaximumRate), 'f', 2));
}

// MPRIS has no mute. A muted player reports 0, and a client that raises the
// volume brings the sound back.
double MprisService::volume() const
{
    return m_muted ? 0.0 : m_volume / 100.0;
}

void MprisService::setVolume(double volume)
{
    if (!std::isfinite(volume))
        return;
    const double percent = std::clamp(volume * 100.0, 0.0, kMaximumVolume);
    m_video->setValue(QStringLiteral("volume"), QString::number(percent, 'f', 1));
    if (m_muted && percent > 0.0)
        m_video->setValue(QStringLiteral("mute"), QStringLiteral("no"));
}

qlonglong MprisService::position() const
{
    if (isIdle())
        return 0;
    return std::llround(m_video->doubleValue(QStringLiteral("time-pos"), 0.0) * 1.0e6);
}

QVariantMap MprisService::metadata() const
{
    QVariantMap map;
    if (isIdle()) {
        map.insert(QStringLiteral("mpris:trackid"), QVariant::fromValue(QDBusObjectPath(QLatin1String(kNoTrack))));
        return map;
    }
    map.insert(QStringLiteral("mpris:trackid"), QVariant::fromValue(QDBusObjectPath(m_trackId)));
    if (m_duration > 0.0)
        map.insert(QStringLiteral("mpris:length"), std::llround(m_duration * 1.0e6));
    if (!m_artUrl.isEmpty())
        map.insert(QStringLiteral("mpris:artUrl"), m_artUrl);
    map.insert(QStringLiteral("xesam:url"), urlFor(m_path));

    const QString title = m_title.isEmpty() ? m_mediaTitle : m_title;
    if (!title.isEmpty())
        map.insert(QStringLiteral("xesam:title"), title);
    if (!m_artists.isEmpty())
        map.insert(QStringLiteral("xesam:artist"), m_artists);
    if (!m_albumArtists.isEmpty())
        map.insert(QStringLiteral("xesam:albumArtist"), m_albumArtists);
    if (!m_album.isEmpty())
        map.insert(QStringLiteral("xesam:album"), m_album);
    if (m_trackNumber > 0)
        map.insert(QStringLiteral("xesam:trackNumber"), m_trackNumber);
    if (!m_genres.isEmpty())
        map.insert(QStringLiteral("xesam:genre"), m_genres);
    return map;
}

bool MprisService::canGoNext() const
{
    if (isIdle())
        return false;
    return m_playlistPos + 1 < m_playlistCount || m_loopPlaylist != QLatin1String("no");
}

bool MprisService::canGoPrevious() const
{
    if (isIdle())
        return false;
    return m_playlistPos > 0 || m_loopPlaylist != QLatin1String("no");
}

bool MprisService::canPlay() const
{
    return !isIdle() || m_playlistCount > 0;
}

bool MprisService::canPause() const
{
    return !isIdle();
}

bool MprisService::canSeek() const
{
    return !isIdle() && m_seekable;
}

#include "MprisService.moc"
