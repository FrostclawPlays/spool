#pragma once

#include <QImage>
#include <QMap>
#include <QOpenGLWidget>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <atomic>

struct mpv_handle;
struct mpv_render_context;

// Video surface that owns a libmpv instance and draws it through mpv's OpenGL
// render API. All demuxing and decoding happens inside libmpv (FFmpeg).
class MpvWidget : public QOpenGLWidget
{
    Q_OBJECT

public:
    enum class Format { None, String, Flag, Int, Double };

    explicit MpvWidget(QWidget *parent = nullptr);
    ~MpvWidget() override;

    bool isValid() const { return m_mpv != nullptr; }

    // Asks libmpv whether it was built with each hwdec backend ("nvdec",
    // "vaapi", "qsv", "vdpau"). Uses throwaway instances, so it is safe to
    // call without a window.
    static QMap<QString, bool> supportedHwdecs(const QStringList &values);

    // Asks libmpv which of the values it accepts for an option, such as the
    // scaling filters it was built with. Like supportedHwdecs(), it uses
    // throwaway instances, and a value is accepted when mpv takes it before
    // initialization.
    static QMap<QString, bool> supportedValues(const QString &option, const QStringList &values);

    // Checks one option=value pair the way mpv does at startup, without changing
    // any running instance. Returns an empty string when mpv accepts it, and
    // mpv's own wording of the problem otherwise ("option not found", ...).
    static QString validateOption(const QString &option, const QString &value);

    // Runs an mpv command asynchronously, e.g. {"loadfile", path, "replace"}.
    void command(const QStringList &args);

    // Runs an mpv command and waits for it to finish, which keeps a sequence of
    // playlist commands in order with the property reads between them. Meant for
    // commands that return at once, such as the playlist commands. Returns false
    // when mpv rejected the command.
    bool commandSync(const QStringList &args);

    // Like command(), but reports the outcome through commandFinished() with the
    // returned id. Returns 0 when mpv refused to queue the command at all.
    quint64 commandWithReply(const QStringList &args);
    // Sets an option or property. Returns false when mpv refused the value, and
    // puts mpv's wording of the reason in *error when it is given. mpv keeps the
    // old value in that case.
    bool setValue(const QString &name, const QString &value, QString *error = nullptr);
    QString stringValue(const QString &name) const;

    // The value an option has in this libmpv when nothing changed it, as text.
    // Empty when mpv has no such option or does not say.
    QString defaultValue(const QString &option) const;
    double doubleValue(const QString &name, double fallback = 0.0) const;

    // Starts delivering propertyChanged() signals for an mpv property. Every
    // listener of the signal sees every observed property, so observing a name that
    // is already observed does nothing. The first call decides the format.
    void observe(const QString &name, Format format);

    // Renders the current frame, with subtitles as they are showing, into an
    // offscreen buffer the size of the picture and returns it. This uses the
    // same rendering path that draws the video on screen, so it works for
    // frames that mpv's own screenshot command cannot convert, such as NVDEC
    // frames that stay in GPU memory. Returns a null image on failure and
    // describes the reason in *error.
    QImage captureFrame(QString *error = nullptr);

signals:
    // value is invalid when the property became unavailable (for example while idle).
    void propertyChanged(const QString &name, const QVariant &value);
    void fileLoaded();
    // Playback resumed after a seek, and also after a file starts.
    void playbackRestarted();
    // The result of a command started with commandWithReply().
    void commandFinished(quint64 id, bool ok, const QString &error);
    void playbackEnded(bool error, const QString &message);
    // A file stopped playing. The reason is mpv's: "eof" when it played to the end,
    // "stop" for Stop, Next, Previous, and a new file, "quit" when mpv shuts down,
    // "error", or "redirect" when the entry turned into other entries. It comes
    // before playbackEnded() and before anything about the next file.
    void fileEnded(const QString &reason);
    void cursorActivity();
    void doubleClicked();
    void wheelScrolled(int steps);

protected:
    void initializeGL() override;
    void paintGL() override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    bool submit(const QStringList &args, quint64 replyId);
    void handleMpvEvents();
    static void wakeupCallback(void *context);
    static void renderUpdateCallback(void *context);

    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_gl = nullptr;
    std::atomic<bool> m_eventsPending{false};
    quint64 m_nextReplyId = 1;
    QSet<QString> m_observed;
};
