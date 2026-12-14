#include "MpvWidget.h"

#include "VideoSettings.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QWheelEvent>
#ifndef Q_OS_WIN
#include <QtGui/qguiapplication_platform.h>
#endif

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <cstdio>
#include <vector>

namespace {

void *getProcAddress(void *, const char *name)
{
    QOpenGLContext *context = QOpenGLContext::currentContext();
    if (!context)
        return nullptr;
    return reinterpret_cast<void *>(context->getProcAddress(name));
}

mpv_format toMpvFormat(MpvWidget::Format format)
{
    switch (format) {
    case MpvWidget::Format::String: return MPV_FORMAT_STRING;
    case MpvWidget::Format::Flag: return MPV_FORMAT_FLAG;
    case MpvWidget::Format::Int: return MPV_FORMAT_INT64;
    case MpvWidget::Format::Double: return MPV_FORMAT_DOUBLE;
    case MpvWidget::Format::None: break;
    }
    return MPV_FORMAT_NONE;
}

} // namespace

QMap<QString, bool> MpvWidget::supportedValues(const QString &option, const QStringList &values)
{
    QMap<QString, bool> result;
    for (const QString &value : values)
        result.insert(value, validateOption(option, value).isEmpty());
    return result;
}

QMap<QString, bool> MpvWidget::supportedHwdecs(const QStringList &values)
{
    // Before mpv_initialize(), setting an option validates it against the
    // backends compiled into this libmpv without touching any hardware.
    return supportedValues(QStringLiteral("hwdec"), values);
}

QString MpvWidget::validateOption(const QString &option, const QString &value)
{
    mpv_handle *handle = mpv_create();
    if (!handle)
        return QStringLiteral("mpv_create() failed");
    const int result = mpv_set_option_string(handle, option.toUtf8().constData(), value.toUtf8().constData());
    mpv_destroy(handle);
    return result >= 0 ? QString() : QString::fromUtf8(mpv_error_string(result));
}

MpvWidget::MpvWidget(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMouseTracking(true);

    m_mpv = mpv_create();
    if (!m_mpv) {
        qCritical("Spool: mpv_create() failed. Is LC_NUMERIC set to \"C\"?");
        return;
    }

    // All options must be set before mpv_initialize().
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "idle", "yes");
    mpv_set_option_string(m_mpv, "keep-open", "no");
    mpv_set_option_string(m_mpv, "input-default-bindings", "no");
    mpv_set_option_string(m_mpv, "input-vo-keyboard", "no");
    mpv_set_option_string(m_mpv, "volume-max", "130");
    mpv_set_option_string(m_mpv, "sub-auto", "fuzzy");
    mpv_set_option_string(m_mpv, "ytdl", "no");
    mpv_set_option_string(m_mpv, "audio-client-name", "Spool");

    // What the video settings dialog saved. Options that mpv reads only at
    // startup are applied here, before mpv_initialize().
    for (const auto &option : VideoSettings::load().startupOptions()) {
        if (mpv_set_option_string(m_mpv, option.first.toUtf8().constData(),
                                  option.second.toUtf8().constData()) < 0)
            fprintf(stderr, "Spool: mpv rejected saved video setting %s=%s\n",
                    option.first.toUtf8().constData(), option.second.toUtf8().constData());
    }

    // Advanced: SPOOL_MPV_OPTIONS="option=value;option=value" passes extra
    // options straight to mpv, for example "hwdec=vaapi;scale=ewa_lanczos".
    // They come after the saved settings, so they win.
    const QList<QByteArray> extraOptions = qgetenv("SPOOL_MPV_OPTIONS").split(';');
    for (const QByteArray &entry : extraOptions) {
        const qsizetype equals = entry.indexOf('=');
        if (equals <= 0)
            continue;
        const QByteArray key = entry.left(equals).trimmed();
        const QByteArray value = entry.mid(equals + 1).trimmed();
        if (mpv_set_option_string(m_mpv, key.constData(), value.constData()) < 0)
            fprintf(stderr, "Spool: mpv rejected option %s=%s\n", key.constData(), value.constData());
    }

    if (mpv_initialize(m_mpv) < 0) {
        qCritical("Spool: mpv_initialize() failed.");
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }

    // Warnings and errors from mpv and FFmpeg go to stderr. Set SPOOL_MPV_LOG
    // to an mpv log level such as "v" or "debug" for more detail.
    const QByteArray logLevel = qEnvironmentVariableIsSet("SPOOL_MPV_LOG")
                                    ? qgetenv("SPOOL_MPV_LOG")
                                    : QByteArray("warn");
    mpv_request_log_messages(m_mpv, logLevel.constData());

    mpv_set_wakeup_callback(m_mpv, &MpvWidget::wakeupCallback, this);

    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (m_gl)
            mpv_render_context_report_swap(m_gl);
    });
}

MpvWidget::~MpvWidget()
{
    if (m_mpv)
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);

    // The render context must be freed while the GL context is current and
    // before the core is destroyed.
    makeCurrent();
    if (m_gl) {
        mpv_render_context_set_update_callback(m_gl, nullptr, nullptr);
        mpv_render_context_free(m_gl);
        m_gl = nullptr;
    }
    doneCurrent();

    if (m_mpv) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

bool MpvWidget::submit(const QStringList &args, quint64 replyId)
{
    if (!m_mpv || args.isEmpty())
        return false;

    std::vector<QByteArray> utf8;
    utf8.reserve(static_cast<size_t>(args.size()));
    for (const QString &arg : args)
        utf8.push_back(arg.toUtf8());

    std::vector<const char *> argv;
    argv.reserve(utf8.size() + 1);
    for (const QByteArray &arg : utf8)
        argv.push_back(arg.constData());
    argv.push_back(nullptr);

    return mpv_command_async(m_mpv, replyId, argv.data()) >= 0;
}

void MpvWidget::command(const QStringList &args)
{
    submit(args, 0);
}

bool MpvWidget::commandSync(const QStringList &args)
{
    if (!m_mpv || args.isEmpty())
        return false;

    std::vector<QByteArray> utf8;
    utf8.reserve(static_cast<size_t>(args.size()));
    for (const QString &arg : args)
        utf8.push_back(arg.toUtf8());

    std::vector<const char *> argv;
    argv.reserve(utf8.size() + 1);
    for (const QByteArray &arg : utf8)
        argv.push_back(arg.constData());
    argv.push_back(nullptr);

    return mpv_command(m_mpv, argv.data()) >= 0;
}

quint64 MpvWidget::commandWithReply(const QStringList &args)
{
    const quint64 id = m_nextReplyId++;
    return submit(args, id) ? id : 0;
}

bool MpvWidget::setValue(const QString &name, const QString &value, QString *error)
{
    if (!m_mpv) {
        if (error)
            *error = QStringLiteral("mpv is not running");
        return false;
    }
    const int result = mpv_set_property_string(m_mpv, name.toUtf8().constData(), value.toUtf8().constData());
    if (result < 0 && error)
        *error = QString::fromUtf8(mpv_error_string(result));
    return result >= 0;
}

QString MpvWidget::defaultValue(const QString &option) const
{
    return stringValue(QStringLiteral("option-info/%1/default-value").arg(option));
}

QString MpvWidget::stringValue(const QString &name) const
{
    if (!m_mpv)
        return {};
    char *raw = mpv_get_property_string(m_mpv, name.toUtf8().constData());
    if (!raw)
        return {};
    const QString result = QString::fromUtf8(raw);
    mpv_free(raw);
    return result;
}

double MpvWidget::doubleValue(const QString &name, double fallback) const
{
    if (!m_mpv)
        return fallback;
    double value = 0.0;
    if (mpv_get_property(m_mpv, name.toUtf8().constData(), MPV_FORMAT_DOUBLE, &value) < 0)
        return fallback;
    return value;
}

void MpvWidget::observe(const QString &name, Format format)
{
    if (!m_mpv || m_observed.contains(name))
        return;
    m_observed.insert(name);
    mpv_observe_property(m_mpv, 0, name.toUtf8().constData(), toMpvFormat(format));
}

void MpvWidget::initializeGL()
{
    if (!m_mpv || m_gl)
        return;

    mpv_opengl_init_params glInit{};
    glInit.get_proc_address = getProcAddress;

    std::vector<mpv_render_param> params;
    params.push_back({MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)});
    params.push_back({MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit});

#ifndef Q_OS_WIN
    // Handing mpv the native display lets it share hardware-decoded frames
    // with the GL context (VA-API on Wayland and X11) without a CPU copy.
    // Windows needs no display handle: mpv finds the GL context of the thread.
    void *waylandDisplay = nullptr;
    void *x11Display = nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // QWaylandApplication exists from Qt 6.5. Older Qt builds skip Wayland interop.
    if (auto *wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        waylandDisplay = wayland->display();
#endif
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        x11Display = x11->display();

    if (waylandDisplay)
        params.push_back({MPV_RENDER_PARAM_WL_DISPLAY, waylandDisplay});
    else if (x11Display)
        params.push_back({MPV_RENDER_PARAM_X11_DISPLAY, x11Display});
#endif

    params.push_back({MPV_RENDER_PARAM_INVALID, nullptr});

    if (mpv_render_context_create(&m_gl, m_mpv, params.data()) < 0) {
        qCritical("Spool: could not create the mpv OpenGL render context.");
        m_gl = nullptr;
        return;
    }
    mpv_render_context_set_update_callback(m_gl, &MpvWidget::renderUpdateCallback, this);
}

void MpvWidget::paintGL()
{
    if (!m_gl) {
        if (QOpenGLContext *context = QOpenGLContext::currentContext()) {
            QOpenGLFunctions *gl = context->functions();
            gl->glClearColor(0.f, 0.f, 0.f, 1.f);
            gl->glClear(GL_COLOR_BUFFER_BIT);
        }
        return;
    }

    const qreal ratio = devicePixelRatioF();
    mpv_opengl_fbo fbo{};
    fbo.fbo = static_cast<int>(defaultFramebufferObject());
    fbo.w = static_cast<int>(width() * ratio);
    fbo.h = static_cast<int>(height() * ratio);
    fbo.internal_format = 0;

    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(m_gl, params);

    // Troubleshooting aid for software renderers that show partial frames:
    // SPOOL_GL_FINISH=1 waits for rendering to complete before Qt composes the frame.
    static const bool finishAfterRender = qEnvironmentVariableIsSet("SPOOL_GL_FINISH");
    if (finishAfterRender)
        QOpenGLContext::currentContext()->functions()->glFinish();
}

QImage MpvWidget::captureFrame(QString *error)
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return QImage();
    };

    if (!m_gl)
        return fail(tr("the video is not being drawn yet"));

    // dwidth and dheight are the picture's size after rotation and pixel aspect
    // correction. Rendering at exactly that size fills the buffer with no bars.
    const int w = static_cast<int>(doubleValue(QStringLiteral("dwidth"), 0.0));
    const int h = static_cast<int>(doubleValue(QStringLiteral("dheight"), 0.0));
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return fail(tr("the video size is not known"));

    makeCurrent();
    if (!context())
        return fail(tr("there is no OpenGL context"));

    QImage image;
    QString reason;
    {
        QOpenGLFramebufferObject target(w, h);
        if (!target.isValid()) {
            reason = tr("could not create a %1x%2 buffer").arg(w).arg(h);
        } else {
            mpv_opengl_fbo fbo{};
            fbo.fbo = static_cast<int>(target.handle());
            fbo.w = w;
            fbo.h = h;
            fbo.internal_format = 0;

            // The same setting as paintGL(). It draws the picture upright in GL's
            // bottom-up coordinates, and toImage() below reads the rows back the
            // right way up. Without it the capture comes out upside down.
            int flipY = 1;
            // Do not wait for the frame's display time; this is not a presented frame.
            int blockForTarget = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                {MPV_RENDER_PARAM_FLIP_Y, &flipY},
                {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTarget},
                {MPV_RENDER_PARAM_INVALID, nullptr},
            };
            const int status = mpv_render_context_render(m_gl, params);
            if (status < 0)
                reason = QString::fromUtf8(mpv_error_string(status));
            else
                image = target.toImage();
        }
        // The buffer has to be destroyed while its context is still current.
    }
    doneCurrent();
    // mpv changed GL state while rendering, so let the widget draw normally again.
    update();

    if (image.isNull())
        return fail(reason.isEmpty() ? tr("the frame could not be read back") : reason);
    return image.convertToFormat(QImage::Format_RGB888);
}

void MpvWidget::mouseMoveEvent(QMouseEvent *event)
{
    emit cursorActivity();
    QOpenGLWidget::mouseMoveEvent(event);
}

void MpvWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        emit doubleClicked();
    QOpenGLWidget::mouseDoubleClickEvent(event);
}

void MpvWidget::wheelEvent(QWheelEvent *event)
{
    const int delta = event->angleDelta().y();
    if (delta != 0)
        emit wheelScrolled(delta > 0 ? 1 : -1);
    event->accept();
}

void MpvWidget::handleMpvEvents()
{
    // Clear the flag first so a wakeup that arrives while we drain re-queues us.
    m_eventsPending.store(false);

    while (m_mpv) {
        mpv_event *event = mpv_wait_event(m_mpv, 0);
        if (event->event_id == MPV_EVENT_NONE)
            break;

        switch (event->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *prop = static_cast<const mpv_event_property *>(event->data);
            const QString name = QString::fromUtf8(prop->name);
            QVariant value;
            if (prop->data) {
                switch (prop->format) {
                case MPV_FORMAT_DOUBLE:
                    value = *static_cast<const double *>(prop->data);
                    break;
                case MPV_FORMAT_FLAG:
                    value = (*static_cast<const int *>(prop->data)) != 0;
                    break;
                case MPV_FORMAT_INT64:
                    value = static_cast<qlonglong>(*static_cast<const int64_t *>(prop->data));
                    break;
                case MPV_FORMAT_STRING:
                    value = QString::fromUtf8(*static_cast<char *const *>(prop->data));
                    break;
                default:
                    break;
                }
            }
            emit propertyChanged(name, value);
            break;
        }
        case MPV_EVENT_LOG_MESSAGE: {
            const auto *message = static_cast<const mpv_event_log_message *>(event->data);
            fprintf(stderr, "[mpv/%s] %s", message->prefix, message->text);
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            emit fileLoaded();
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            emit playbackRestarted();
            break;
        case MPV_EVENT_COMMAND_REPLY:
            // Commands sent with command() use id 0 and are not reported.
            if (event->reply_userdata != 0) {
                emit commandFinished(event->reply_userdata, event->error >= 0,
                                     event->error >= 0 ? QString()
                                                       : QString::fromUtf8(mpv_error_string(event->error)));
            }
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<const mpv_event_end_file *>(event->data);
            QString reason;
            switch (end->reason) {
            case MPV_END_FILE_REASON_EOF: reason = QStringLiteral("eof"); break;
            case MPV_END_FILE_REASON_STOP: reason = QStringLiteral("stop"); break;
            case MPV_END_FILE_REASON_QUIT: reason = QStringLiteral("quit"); break;
            case MPV_END_FILE_REASON_ERROR: reason = QStringLiteral("error"); break;
            case MPV_END_FILE_REASON_REDIRECT: reason = QStringLiteral("redirect"); break;
            default: reason = QStringLiteral("unknown"); break;
            }
            emit fileEnded(reason);
            if (end->reason == MPV_END_FILE_REASON_ERROR)
                emit playbackEnded(true, QString::fromUtf8(mpv_error_string(end->error)));
            else
                emit playbackEnded(false, QString());
            break;
        }
        default:
            break;
        }
    }
}

void MpvWidget::wakeupCallback(void *context)
{
    auto *self = static_cast<MpvWidget *>(context);
    if (!self->m_eventsPending.exchange(true))
        QMetaObject::invokeMethod(self, [self] { self->handleMpvEvents(); }, Qt::QueuedConnection);
}

void MpvWidget::renderUpdateCallback(void *context)
{
    auto *self = static_cast<MpvWidget *>(context);
    QMetaObject::invokeMethod(self, [self] { self->update(); }, Qt::QueuedConnection);
}
