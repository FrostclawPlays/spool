#include "SingleInstance.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

constexpr int kProtocolVersion = 1;
constexpr int kConnectTimeoutMs = 500;
constexpr int kAnswerTimeoutMs = 3000;      // how long a launch waits for the running copy
constexpr int kLockTimeoutMs = 3000;
constexpr qsizetype kMaxRequestBytes = 4 * 1024 * 1024;
constexpr int kClientIdleMs = 5000;         // a connection that sends nothing is dropped
constexpr qsizetype kMaxTokenChars = 4096;  // the protocol sets no limit, so Spool does

QByteArray encode(const SingleInstance::Request &request)
{
    QJsonArray targets;
    for (const QString &target : request.targets)
        targets.append(target);
    QJsonObject object;
    object.insert(QStringLiteral("version"), kProtocolVersion);
    object.insert(QStringLiteral("targets"), targets);
    object.insert(QStringLiteral("enqueue"), request.enqueue);
    object.insert(QStringLiteral("shuffle"), request.shuffle);
    // Older copies read the same version and skip this key, so launches between
    // copies of different versions still work, without the token.
    if (!request.activationToken.isEmpty())
        object.insert(QStringLiteral("token"), request.activationToken);
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

bool decode(const QByteArray &line, SingleInstance::Request *request)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    const QJsonObject object = document.object();
    if (object.value(QStringLiteral("version")).toInt() != kProtocolVersion)
        return false;
    const auto targets = object.value(QStringLiteral("targets")).toArray();
    for (const auto &value : targets)
        request->targets << value.toString();
    request->enqueue = object.value(QStringLiteral("enqueue")).toBool();
    request->shuffle = object.value(QStringLiteral("shuffle")).toBool();
    const QString token = object.value(QStringLiteral("token")).toString();
    if (token.size() <= kMaxTokenChars)
        request->activationToken = token;
    return true;
}

} // namespace

// One socket per user and per display, so a copy on another display, or in another
// login session with its own runtime directory, is not mistaken for this one.
//
// Windows has no socket files. A local socket there is a named pipe, and pipe names
// are shared by everyone on the machine, so the name carries the user and the
// session: two people on one machine, or the same person in two remote sessions,
// each get their own copy of Spool.
QString SingleInstance::socketPath()
{
#ifdef Q_OS_WIN
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const QByteArray identity = qgetenv("USERNAME") + '|' + QByteArray::number(static_cast<qulonglong>(session));
    const QString tag = QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha1).toHex().left(12));
    return QStringLiteral("spool-") + tag;
#else
    QString directory = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (directory.isEmpty())
        directory = QDir::tempPath();
    const QByteArray display = qgetenv("WAYLAND_DISPLAY") + '|' + qgetenv("DISPLAY");
    const QString tag = QString::fromLatin1(QCryptographicHash::hash(display, QCryptographicHash::Sha1).toHex().left(8));
    return directory + QStringLiteral("/spool-") + tag + QStringLiteral(".sock");
#endif
}

// The lock that makes the choice between "first copy" and "later launch" one step.
// A pipe name is no file name, so on Windows the lock sits in the temporary folder.
QString SingleInstance::lockPath(const QString &socket)
{
#ifdef Q_OS_WIN
    return QDir::tempPath() + QLatin1Char('/') + socket + QStringLiteral(".lock");
#else
    return socket + QStringLiteral(".lock");
#endif
}

SingleInstance::Request SingleInstance::makeRequest(const QStringList &arguments, bool enqueue, bool shuffle)
{
    Request request;
    request.enqueue = enqueue;
    request.shuffle = shuffle;
    for (const QString &argument : arguments) {
        const QString text = argument.trimmed();
        if (text.isEmpty())
            continue;
        // The same test the player applies: anything with "://" is an address.
        request.targets << (text.contains(QStringLiteral("://")) ? text : QFileInfo(text).absoluteFilePath());
    }
    return request;
}

// Sends the request and waits for the running copy to say it has it.
bool SingleInstance::forward(const QString &path, const Request &request)
{
#ifdef Q_OS_WIN
    // Windows keeps a window from taking the focus unless the program in front allows
    // it. This process was just started by the person, which is why it may hand the
    // permission on to the copy that shows the files.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(kConnectTimeoutMs))
        return false; // nobody listens: no file, or a file left behind by a copy that died

    socket.write(encode(request));
    if (!socket.waitForBytesWritten(kConnectTimeoutMs))
        return false;
    if (!socket.waitForReadyRead(kAnswerTimeoutMs) || !socket.readAll().startsWith("ok")) {
        std::fputs("Spool: the running copy did not answer, so this one starts on its own.\n", stderr);
        return false;
    }
    return true;
}

SingleInstance::Role SingleInstance::claim(const Request &request, SingleInstance **instance, QObject *parent)
{
    *instance = nullptr;
    const QString path = socketPath();

    // Two launches at the same moment, as when a file manager starts one copy per
    // file, must not both become the first copy. The lock covers the whole
    // decision, so the second launch sees the socket the first one made.
    QLockFile lock(lockPath(path));
    lock.setStaleLockTime(15000);
    if (!lock.tryLock(kLockTimeoutMs))
        return Role::Alone;

    if (forward(path, request))
        return Role::Forwarded;

    auto *candidate = new SingleInstance(parent);
    // A connection just failed, so a socket file that is still there belongs to a
    // copy that is gone.
    QLocalServer::removeServer(path);
    candidate->m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!candidate->m_server->listen(path)) {
        std::fprintf(stderr, "Spool: cannot listen on %s (%s), so later launches open their own window.\n",
                     qPrintable(path), qPrintable(candidate->m_server->errorString()));
        delete candidate;
        return Role::Alone;
    }
    *instance = candidate;
    return Role::Primary;
}

SingleInstance::SingleInstance(QObject *parent)
    : QObject(parent)
{
    m_server = new QLocalServer(this);
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstance::onConnection);
}

SingleInstance::~SingleInstance()
{
    m_server->close(); // removes the socket file
}

void SingleInstance::onConnection()
{
    while (QLocalSocket *socket = m_server->nextPendingConnection())
        serve(socket);
}

void SingleInstance::serve(QLocalSocket *socket)
{
    socket->setParent(this);
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);

    // A client that connects and says nothing must not hold the socket for good.
    auto *idle = new QTimer(socket);
    idle->setSingleShot(true);
    connect(idle, &QTimer::timeout, socket, &QLocalSocket::abort);
    idle->start(kClientIdleMs);

    connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
        // The request is one line. Wait for all of it.
        static const char *const kBuffer = "spool-request-buffer";
        QByteArray data = socket->property(kBuffer).toByteArray() + socket->readAll();
        if (data.size() > kMaxRequestBytes) {
            socket->abort();
            return;
        }
        const qsizetype end = data.indexOf('\n');
        if (end < 0) {
            socket->setProperty(kBuffer, data);
            return;
        }
        socket->setProperty(kBuffer, QByteArray());

        Request request;
        const bool valid = decode(data.left(end), &request);
        socket->write(valid ? "ok\n" : "error\n");
        socket->flush();
        socket->disconnectFromServer();
        if (valid)
            emit received(request);
    });
}
