#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QLocalServer;
class QLocalSocket;

// Lets one copy of Spool serve every launch. The first copy listens on a local
// socket in the user's runtime directory (on Windows, a named pipe). A later launch
// finds that socket, sends it the files from its command line, and exits, so the
// files play in the window that is already open.
//
// A local socket does not need the D-Bus session bus, so it also works on a bare
// console and in containers, and it does not depend on MPRIS being on.
class SingleInstance : public QObject
{
    Q_OBJECT

public:
    struct Request
    {
        QStringList targets; // absolute paths and URLs, empty to only bring the window forward
        bool enqueue = false; // add to the playlist instead of replacing it
        bool shuffle = false; // turn Shuffle on first
        // The token a launcher gave this launch in XDG_ACTIVATION_TOKEN, which the
        // running copy hands to the compositor to focus its window. Empty without one.
        QString activationToken;
    };

    enum class Role {
        Primary,   // this process is the one copy, and listens
        Forwarded, // a running copy has the request, and this process should exit
        Alone,     // no hand-over and no listening: run on without single-instance behavior
    };

    // Called once at startup, before any window exists. Hands the request to a
    // running copy, or becomes the copy that later launches talk to.
    static Role claim(const Request &request, SingleInstance **instance, QObject *parent);

    // Turns command-line words into a request: relative paths become absolute, as
    // the running copy has another working directory, and URLs stay as they are.
    static Request makeRequest(const QStringList &arguments, bool enqueue, bool shuffle);

    ~SingleInstance() override;

signals:
    // A later launch handed this copy a request.
    void received(const SingleInstance::Request &request);

private:
    explicit SingleInstance(QObject *parent);
    static QString socketPath();
    static QString lockPath(const QString &socket);
    static bool forward(const QString &path, const Request &request);
    void onConnection();
    void serve(QLocalSocket *socket);

    QLocalServer *m_server = nullptr;
};
