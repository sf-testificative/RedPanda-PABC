#ifndef INTELLISENSEMANAGER_H
#define INTELLISENSEMANAGER_H

#include <QObject>
#include <QProcess>
#include <QJsonObject>
#include <QHash>
#include <QVector>
#include <QStringList>
#include <QByteArray>

#include "qsynedit/types.h"
#include "common.h"

class QEventLoop;
class Editor;

class IntelliSenseManager : public QObject
{
    Q_OBJECT
public:
    static IntelliSenseManager& instance();

    // Delete copy constructor and assignment operator
    IntelliSenseManager(const IntelliSenseManager&) = delete;
    IntelliSenseManager& operator=(const IntelliSenseManager&) = delete;

    // IntelliSense operations
    void startIntelli();
    void killIntelli();
    void restartIntelli();

    // Document operations
    void connectEvents();
    void didOpen(const QString& filename, Editor* editor);
    void didClose(const QString& filename);
    void didChange(const QString& filename, const QString& fulltext);
    void didSave(const QString& filename);

    // Code analysis
    QVector<IntelliCompletionItem> completion(const QSynedit::BufferCoord& pos,
                                              const QString& filename);
    QString hover(const QSynedit::BufferCoord& pos, const QString& filename);

private:
    explicit IntelliSenseManager(QObject* parent = nullptr);

    // LSP communication
    void initializeLSP();
    bool ensureInitialized(int timeoutMs);
    void sendMessage(const QJsonObject& message);
    void sendNotification(const QString& method, const QJsonObject& params);
    QJsonObject sendRequestSync(const QString& method,
                                const QJsonObject& params,
                                int timeoutMs);
    void processIncoming();
    void dispatchMessage(const QJsonObject& message);
    void flushPendingNotifications();
    QString uriForFile(const QString& filename) const;
    void logMessage(const QString& text);

    // Member variables
    QProcess* intelliProcess = nullptr;
    QByteArray readBuffer;
    int requestId = 0;
    int initializeRequestId = -1;
    bool initialized = false;
    bool initializeSent = false;
    bool requestInProgress = false;
    int waitingId = -1;
    QEventLoop* waitLoop = nullptr;
    QHash<int, QJsonObject> responses;

    QHash<QString, int> documentVersions;
    QHash<QString, QString> documentTexts;
    qint64 lastStartAttempt = 0;

    // ZMQ communication
    /*
     * zmq::context_t context;
     * zmq::socket_t requester;
     */
};

#endif // INTELLISENSEMANAGER_H

/*
 * #ifndef INTELLISENSEMANAGER_H
 * #define INTELLISENSEMANAGER_H
 *
 * #include <QObject>
 * #include <QProcess>
 * #include <QUrl>
 * #include <QHash>
 *
 * #include <zmq.hpp>
 * #include "qsynedit/types.h"
 * #include "editor.h"
 *
 * class IntelliSenseManager : public QObject
 * {
 *     Q_OBJECT
 * public:
 *     static IntelliSenseManager& instance();
 *
 *     // Delete copy constructor and assignment operator
 *     IntelliSenseManager(const IntelliSenseManager&) = delete;
 *     IntelliSenseManager& operator=(const IntelliSenseManager&) = delete;
 *
 *     // IntelliSense operations
 *     void startIntelli();
 *     void killIntelli();
 *     void restartIntelli();
 *
 *     // Document operations
 *     void connectEvents();
 *     void didOpen(const QString& filename, Editor* editor);
 *     void didClose(const QString& filename);
 *     void didChange(const QString& filename, const QString& fulltext);
 *     void didSave(const QString& filename);
 *
 *     // Code analysis
 *     QStringList callIntelli(const QSynedit::BufferCoord& pos,
 *                             const QString& filename,
 *                             const QString& request_type);
 *
 * private:
 *     explicit IntelliSenseManager(QObject* parent = nullptr);
 *
 *     // LSP communication
 *     void initializeLSP(const QString& filename);
 *     QString sendMessage(const std::string& message);
 *
 *     // Member variables
 *     QHash<QString, int> documentVersions; // Tracks document versions
 *     int requestId = 0;
 *     QProcess* intelliProcess = nullptr;
 *
 *     // ZMQ communication
 *     zmq::context_t context;
 *     zmq::socket_t requester;
 * };
 *
 * #endif // INTELLISENSEMANAGER_H
 */
