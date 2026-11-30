#ifndef EXTERNALCOMPILERMANAGER_H
#define EXTERNALCOMPILERMANAGER_H

#include <QObject>
#include <QProcess>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include "settings.h"

class ExternalCompilerManager : public QObject
{
    Q_OBJECT

public:
    static ExternalCompilerManager& instance();
    ExternalCompilerManager(const ExternalCompilerManager&) = delete;
    ExternalCompilerManager& operator=(const ExternalCompilerManager&) = delete;

    void setDebugMode(int);
    void startCompiler();
    void killCompiler();
    void restartCompiler();
    void compile(const QString& filepath);
    void scheduleRestart(int msecs);

    bool compiling() const;
    QString lastOutputFile() const;

    QString findPascalABCNET(const QString& exename);
    QString findAdapter(const QString& exename);
    QString findToolingRoot() const;
    static QString findDotnet();
    static bool hasNet10Runtime();

private:
    explicit ExternalCompilerManager(QObject *parent = nullptr);
    ~ExternalCompilerManager();

    void error(const QString& msg);
    bool ensureStarted();
    bool sendRequest(const QJsonObject& request);
    void processLine(const QByteArray& line);
    void processCompileResponse(const QJsonObject& response);
    void logToPanel(const QString& text);

    QProcess* controllerProcess;
    QByteArray readBuffer;
    QHash<int, QString> pendingRequests;
    int nextRequestId = 0;
    int pingRequestId = -1;
    QString currentFileName;
    QString mLastOutputFile;
    bool mCompiling = false;
    int debugMode = 0;

    /*
     * QProcess* compilerProcess;
     * QProcess* adapterProcess;
     * QTimer timer;
     * zmq::context_t context;
     * zmq::socket_t requester;
     */
};

#endif // EXTERNALCOMPILERMANAGER_H

/*
 * #ifndef EXTERNALCOMPILERMANAGER_H
 * #define EXTERNALCOMPILERMANAGER_H
 *
 * #include <QObject>
 * #include <QProcess>
 * #include <QTimer>
 * #include <zmq.hpp>
 * #include "settings.h"
 *
 * class ExternalCompilerManager : public QObject
 * {
 *     Q_OBJECT
 *
 * public:
 *     static ExternalCompilerManager& instance();
 *     ExternalCompilerManager(const ExternalCompilerManager&) = delete;
 *     ExternalCompilerManager& operator=(const ExternalCompilerManager&) = delete;
 *
 *     void setDebugMode(int);
 *     void startCompiler();
 *     void killCompiler();
 *     void restartCompiler();
 *     void compile(const QString& filepath);
 *     void scheduleRestart(int msecs);
 *
 *     int debugMode = 0; // 0 = Release, 1 = Debug
 *
 *     QString findPascalABCNET(const QString& exename);
 *     QString findAdapter(const QString& exename);
 *
 * private:
 *     explicit ExternalCompilerManager(QObject *parent = nullptr);
 *     ~ExternalCompilerManager();
 *
 *     void error(const QString& msg);
 *     void sendMessage(const std::string& message);
 *     void resetZmqSocket();
 *
 *     QProcess* compilerProcess;
 *     QProcess* adapterProcess;
 *     QTimer timer;
 *
 *     zmq::context_t context;
 *     zmq::socket_t requester;
 * };
 *
 * #endif // EXTERNALCOMPILERMANAGER_H
 */
