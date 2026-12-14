#include "HwProbe.h"
#include "HwReport.h"
#include "MainWindow.h"
#include "SingleInstance.h"
#include "WaylandBridge.h"

#include <QApplication>
#include <QIcon>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSurfaceFormat>
#include <QTimer>

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#ifndef SPOOL_VERSION
#define SPOOL_VERSION "dev"
#endif

namespace {

void setupParser(QCommandLineParser &parser)
{
    parser.setApplicationDescription(
        QStringLiteral("Native media player built on Qt 6 and libmpv."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(
        QStringLiteral("hw-report"),
        QStringLiteral("Print the hardware video decode check (NVDEC, UVD, VCN, Quick Sync) and exit.")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("enqueue"),
        QStringLiteral("Add the files to the playlist of the running Spool instead of replacing it.")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("shuffle"), QStringLiteral("Turn Shuffle on before the files are opened.")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("new-instance"),
        QStringLiteral("Start a separate copy of Spool instead of handing the files to the running one.")));
    parser.addPositionalArgument(QStringLiteral("media"),
                                 QStringLiteral("Files or URLs to play."),
                                 QStringLiteral("[media...]"));
}

// Options that only print text. They run before any GUI object exists, so they
// work without a display, for example over SSH and in scripts.
bool isConsoleOnlyRequest(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i) {
        const char *argument = argv[i];
        if (std::strcmp(argument, "--hw-report") == 0 || std::strcmp(argument, "--help") == 0
            || std::strcmp(argument, "-h") == 0 || std::strcmp(argument, "--version") == 0
            || std::strcmp(argument, "-v") == 0)
            return true;
    }
    return false;
}

#ifdef Q_OS_WIN
// Spool is a window program, so Windows gives it no console. Started from a console
// without redirection, it has no standard output at all. This attaches to that
// console so that the text of --help, --version, and --hw-report shows there. The
// spool.com next to spool.exe does the same job without this, and waits for the
// text, which the shell does not do for a window program. Output that goes to a file
// or a pipe already has its handle and is left alone. The console's code page is set
// to UTF-8 for the text and put back when the program ends.
UINT g_savedCodePage = 0;

void restoreConsoleCodePage()
{
    std::fflush(stdout);
    std::fflush(stderr);
    if (g_savedCodePage)
        SetConsoleOutputCP(g_savedCodePage);
}

void attachParentConsole()
{
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE)
        return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    std::freopen("CONOUT$", "w", stdout);
    std::freopen("CONOUT$", "w", stderr);
    g_savedCodePage = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    // QCommandLineParser ends the program with exit() after --help and --version, so
    // the code page is put back from here and not from a destructor.
    std::atexit(restoreConsoleCodePage);
}
#endif

int runConsoleOnly(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    attachParentConsole();
#endif
    QCoreApplication core(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    QCoreApplication::setApplicationName(QStringLiteral("Spool"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SPOOL_VERSION));

    QCommandLineParser parser;
    setupParser(parser);
    parser.process(core); // prints help or the version, then exits

    if (parser.isSet(QStringLiteral("hw-report"))) {
        const QString text = HwProbe::toText(runHardwareReport());
        std::fputs(text.toUtf8().constData(), stdout);
    }
    return 0;
}

} // namespace

int main(int argc, char *argv[])
{
    if (isConsoleOnlyRequest(argc, argv))
        return runConsoleOnly(argc, argv);

    // A launcher that starts Spool puts a token for the compositor in the
    // environment. It is read before Qt starts, as Qt takes the token for its own
    // window and removes it.
    const QString launcherToken = QString::fromUtf8(qgetenv("XDG_ACTIVATION_TOKEN"));

#ifdef Q_OS_WIN
    // The graphics driver's own OpenGL. Qt's other choices on Windows are layers
    // that mpv's hardware decoding cannot share frames with.
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
#endif

    // libmpv renders through OpenGL. A 3.3 core profile is available on every
    // current Mesa, NVIDIA, AMD, and Intel driver and is what mpv's renderer prefers.
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setVersion(3, 3);
    format.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);

    // mpv refuses to start unless LC_NUMERIC is "C", and Qt resets the locale
    // while it initializes, so this has to happen after QApplication exists.
    std::setlocale(LC_NUMERIC, "C");

    QApplication::setApplicationName(QStringLiteral("Spool"));
    QApplication::setOrganizationName(QStringLiteral("Spool"));
    QApplication::setApplicationVersion(QStringLiteral(SPOOL_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("spool"));
    // The installed icon when there is one, and the built-in copy when running from a build folder.
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("spool"), QIcon(QStringLiteral(":/icons/spool.png"))));

    QCommandLineParser parser;
    setupParser(parser);
    parser.process(app);

    const QStringList targets = parser.positionalArguments();
    const bool shuffle = parser.isSet(QStringLiteral("shuffle"));

    // A running copy gets the files and this process ends. Otherwise this process is
    // the copy that later launches talk to.
    SingleInstance *instance = nullptr;
    if (!parser.isSet(QStringLiteral("new-instance"))) {
        SingleInstance::Request request =
            SingleInstance::makeRequest(targets, parser.isSet(QStringLiteral("enqueue")), shuffle);
        request.activationToken = launcherToken;
        if (SingleInstance::claim(request, &instance, &app) == SingleInstance::Role::Forwarded)
            return 0;
    }

    // Declared before the window and after the application, so the window goes first
    // and the application last.
    std::unique_ptr<WaylandBridge> wayland(WaylandBridge::create());

    MainWindow window;
    if (instance) {
        QObject::connect(instance, &SingleInstance::received, &window,
                         [&window](const SingleInstance::Request &request) {
                             window.bringToFront(request.activationToken);
                             window.handleLaunch(request.targets, request.enqueue, request.shuffle);
                         });
    }
    window.show();

    if (!targets.isEmpty() || shuffle) {
        // Wait one event loop turn so the video surface exists before playback starts.
        QTimer::singleShot(0, &window, [&window, targets, shuffle] { window.handleLaunch(targets, false, shuffle); });
    }

    return app.exec();
}
