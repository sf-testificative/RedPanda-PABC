#include "externalcompilermanager.h"

#include <QDebug>
#include <QDir>
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QStandardPaths>
#include <QTimer>

#include "mainwindow.h"
#include "settings.h"

namespace {

const char* const CONTROLLER_DLL = "PABCCompilerController.dll";
const char* const LANGUAGE_SERVER_DLL = "PascalABCNet.LanguageServer.dll";

bool isNet10ToolingDirectory(const QString& path)
{
    if (path.isEmpty())
        return false;
    QDir dir(path);
    return dir.exists(CONTROLLER_DLL)
            && dir.exists(LANGUAGE_SERVER_DLL)
            && dir.exists("PABCCompilerController.runtimeconfig.json");
}

QString normalizedDir(const QString& path)
{
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

} // namespace

ExternalCompilerManager& ExternalCompilerManager::instance()
{
    static ExternalCompilerManager instance(nullptr);
    return instance;
}

ExternalCompilerManager::ExternalCompilerManager(QObject* parent)
    : QObject(parent),
      controllerProcess(nullptr)
{
}

ExternalCompilerManager::~ExternalCompilerManager()
{
    QProcess* process = controllerProcess;
    controllerProcess = nullptr;
    if (!process)
        return;

    process->disconnect(this);
    if (process->state() != QProcess::NotRunning) {
        process->write("{\"id\":0,\"command\":\"shutdown\"}\n");
        process->closeWriteChannel();
        if (!process->waitForFinished(3000)) {
            process->terminate();
            if (!process->waitForFinished(2000))
                process->kill();
        }
    }
    delete process;
}

void ExternalCompilerManager::setDebugMode(int state)
{
    debugMode = state;
}

QString ExternalCompilerManager::findAdapter(const QString& exename)
{
    /*
     * QStringList possiblePaths = {
     *     QCoreApplication::applicationDirPath() + "/../../" +
     *         QString("%1/share/%2/adapter/").arg(PREFIX).arg(APP_NAME) + exename,
     *     QCoreApplication::applicationDirPath() + "/" + exename,
     *     QCoreApplication::applicationDirPath() + "/adapter/" + exename,
     *     QCoreApplication::applicationDirPath() + "/../adapter/" + exename,
     *     QStandardPaths::findExecutable(exename)
     * };
     *
     * for (const QString& path : possiblePaths) {
     *     QFileInfo fi(path);
     *     if (fi.exists() && fi.isFile()) {
     *         qDebug() << "Found adapter at:" << fi.absoluteFilePath();
     *         return fi.absoluteFilePath();
     *     }
     * }
     */
    Q_UNUSED(exename);
    return QString();
}

QString ExternalCompilerManager::findPascalABCNET(const QString& exename)
{
    /*
     * QStringList possiblePaths = {
     *     QCoreApplication::applicationDirPath() + "/../../" +
     *         QString("%1/share/%2/PascalABCNETLinux").arg(PREFIX).arg(APP_NAME),
     *     QCoreApplication::applicationDirPath() + "/../../../PascalABCNETLinux"
     * };
     *
     * for (const QString& path : possiblePaths) {
     *     QFile file(path + "/" + exename);
     *     if (file.exists()) {
     *         return file.fileName();
     *     }
     * }
     */
    Q_UNUSED(exename);
    return QString();
}

QString ExternalCompilerManager::findDotnet()
{
    return QStandardPaths::findExecutable("dotnet");
}

bool ExternalCompilerManager::hasNet10Runtime()
{
    const QString dotnet = findDotnet();
    if (dotnet.isEmpty())
        return false;

    QProcess process;
    process.start(dotnet, QStringList{"--list-runtimes"});
    if (!process.waitForFinished(5000)) {
        process.kill();
        return false;
    }
    const QString output = QString::fromUtf8(process.readAllStandardOutput());
    return output.contains("Microsoft.NETCore.App 10.");
}

QString ExternalCompilerManager::findToolingRoot() const
{
    QStringList candidates;

    const QString envRoot = qEnvironmentVariable("PABCNET_TOOLING_HOME");
    if (!envRoot.isEmpty())
        candidates << envRoot;

    if (pSettings) {
        const QString settingsRoot = pSettings->compiler().getToolingPath();
        if (!settingsRoot.isEmpty())
            candidates << settingsRoot;
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    candidates << appDir + QString("/../share/%1/pascalabcnet").arg(APP_NAME);
    candidates << appDir + QString("/../../share/%1/pascalabcnet").arg(APP_NAME);
    candidates << appDir + QString("/../usr/share/%1/pascalabcnet").arg(APP_NAME);
    candidates << appDir + QString("/../../usr/share/%1/pascalabcnet").arg(APP_NAME);
    candidates << appDir + QString("/../../share/%1/PascalABCNETLinux").arg(APP_NAME);

    for (const QString& candidate : candidates) {
        const QString path = normalizedDir(candidate);
        if (isNet10ToolingDirectory(path)) {
            qDebug() << "Found PascalABC.NET tooling at:" << path;
            return path;
        }
    }
    return QString();
}

bool ExternalCompilerManager::ensureStarted()
{
    if (controllerProcess && controllerProcess->state() != QProcess::NotRunning)
        return true;

    return false;
}

void ExternalCompilerManager::startCompiler()
{
    if (ensureStarted())
        return;

    const QString toolingRoot = findToolingRoot();
    if (toolingRoot.isEmpty()) {
        logToPanel(tr("PascalABC.NET compiler was not found. "
                      "Install the .NET 10 tooling into %1/pascalabcnet.")
                   .arg(QString("share/%1").arg(APP_NAME)));
        return;
    }

    const QString dotnet = findDotnet();
    if (dotnet.isEmpty()) {
        logToPanel(tr("dotnet was not found in PATH. "
                      "The .NET 10 runtime is required to compile and run PascalABC.NET programs."));
        return;
    }
    if (!hasNet10Runtime()) {
        logToPanel(tr("The .NET 10 runtime was not found (dotnet --list-runtimes). "
                      "Install it to compile PascalABC.NET programs."));
        return;
    }

    if (controllerProcess) {
        QProcess* stale = controllerProcess;
        controllerProcess = nullptr;
        stale->disconnect(this);
        stale->deleteLater();
    }

    controllerProcess = new QProcess(this);
    controllerProcess->setProgram(dotnet);
    controllerProcess->setArguments(QStringList{ toolingRoot + "/" + CONTROLLER_DLL });
    controllerProcess->setWorkingDirectory(toolingRoot);
    controllerProcess->setProcessChannelMode(QProcess::SeparateChannels);

    connect(controllerProcess, &QProcess::readyReadStandardOutput, this, [this]() {
        readBuffer.append(controllerProcess->readAllStandardOutput());
        int newline;
        while ((newline = readBuffer.indexOf('\n')) >= 0) {
            QByteArray line = readBuffer.left(newline);
            readBuffer.remove(0, newline + 1);
            if (!line.trimmed().isEmpty())
                processLine(line);
        }
    });
    connect(controllerProcess, &QProcess::readyReadStandardError,
            this, [this]() {
        const QString text = QString::fromUtf8(controllerProcess->readAllStandardError()).trimmed();
        if (!text.isEmpty())
            logToPanel(text);
    });
    connect(controllerProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this](int exitCode, QProcess::ExitStatus status) {
        Q_UNUSED(status);
        logToPanel(tr("PascalABC.NET compiler controller stopped (exit code %1).").arg(exitCode));
        readBuffer.clear();
        mCompiling = false;
        mLastOutputFile.clear();

        const QStringList pending = pendingRequests.values();
        pendingRequests.clear();
        if (controllerProcess) {
            controllerProcess->deleteLater();
            controllerProcess = nullptr;
        }
        if (!pending.isEmpty() && pMainWindow) {
            for (const QString& file : pending) {
                PCompileIssue issue = std::make_shared<CompileIssue>();
                issue->filename = file;
                issue->line = 0;
                issue->column = 0;
                issue->endColumn = 0;
                issue->description = tr("The PascalABC.NET compiler stopped unexpectedly.");
                issue->type = CompileIssueType::Error;
                pMainWindow->onCompileIssue(issue);
            }
            pMainWindow->onCompileFinished(pending.last(), false);
        }
    });

    logToPanel(tr("Starting PascalABC.NET compiler controller: %1").arg(toolingRoot));
    controllerProcess->start(QIODevice::ReadWrite);
    if (!controllerProcess->waitForStarted(5000)) {
        logToPanel(tr("Failed to start the PascalABC.NET compiler controller: %1")
                   .arg(controllerProcess->errorString()));
        QProcess* failed = controllerProcess;
        controllerProcess = nullptr;
        failed->disconnect(this);
        failed->deleteLater();
        return;
    }

    QJsonObject ping;
    pingRequestId = ++nextRequestId;
    ping["id"] = pingRequestId;
    ping["command"] = "ping";
    sendRequest(ping);
}

void ExternalCompilerManager::killCompiler()
{
    QProcess* process = controllerProcess;
    if (!process)
        return;

    process->disconnect(this);

    if (process->state() != QProcess::NotRunning) {
        process->write("{\"command\":\"shutdown\"}\n");
        process->closeWriteChannel();
        if (!process->waitForFinished(3000)) {
            process->terminate();
            if (!process->waitForFinished(2000))
                process->kill();
        }
    }
    controllerProcess = nullptr;
    process->deleteLater();
    readBuffer.clear();
    pendingRequests.clear();
    mCompiling = false;
}

void ExternalCompilerManager::restartCompiler()
{
    killCompiler();
    startCompiler();
}

bool ExternalCompilerManager::sendRequest(const QJsonObject& request)
{
    if (!controllerProcess || controllerProcess->state() != QProcess::Running) {
        logToPanel(tr("Cannot send a request: the PascalABC.NET compiler controller is not running."));
        return false;
    }
    QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);
    line.append('\n');
    if (controllerProcess->write(line) != line.size()) {
        logToPanel(tr("Failed to write a request to the PascalABC.NET compiler controller."));
        return false;
    }
    return true;
}

void ExternalCompilerManager::processLine(const QByteArray& line)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        logToPanel(QString::fromUtf8(line));
        return;
    }

    const QJsonObject response = document.object();
    const int id = response.value("id").toInt(-1);

    if (id == pingRequestId) {
        if (response.value("result").toString() == "PONG") {
            logToPanel(tr("PascalABC.NET compiler is ready (worker PID %1, %2 MB).")
                       .arg(response.value("workerPid").toInt(-1))
                       .arg(response.value("workingSetMB").toInt(-1)));
        }
        return;
    }

    if (pendingRequests.contains(id)) {
        processCompileResponse(response);
        return;
    }

    const QString message = response.value("message").toString();
    if (!message.isEmpty())
        logToPanel(message);
}

void ExternalCompilerManager::processCompileResponse(const QJsonObject& response)
{
    const int id = response.value("id").toInt(-1);
    const QString sourceFile = response.value("fileName").toString(pendingRequests.value(id));
    pendingRequests.remove(id);

    const bool success = response.value("success").toBool(false);
    const QString message = response.value("message").toString();

    if (!message.isEmpty())
        logToPanel(message);

    if (success) {
        mLastOutputFile = response.value("outputFile").toString();
        if (mLastOutputFile.isEmpty()) {
            logToPanel(tr("The compiler reported success but produced no output file."));
        } else {
            logToPanel(tr("Successfully compiled %1 -> %2")
                       .arg(sourceFile, mLastOutputFile));
        }
    } else {
        mLastOutputFile.clear();
        const QJsonArray diagnostics = response.value("diagnostics").toArray();
        for (const QJsonValue& value : diagnostics) {
            const QJsonObject diagnostic = value.toObject();
            PCompileIssue issue = std::make_shared<CompileIssue>();
            issue->filename = diagnostic.value("fileName").toString(sourceFile);
            issue->line = diagnostic.value("line").toInt(0);
            issue->column = diagnostic.value("column").toInt(0);
            issue->endColumn = 0;
            issue->description = diagnostic.value("message").toString();
            const QString severity = diagnostic.value("severity").toString().toLower();
            if (severity == "warning")
                issue->type = CompileIssueType::Warning;
            else if (severity == "info")
                issue->type = CompileIssueType::Info;
            else if (severity == "note")
                issue->type = CompileIssueType::Note;
            else
                issue->type = CompileIssueType::Error;
            pMainWindow->onCompileIssue(issue);
        }
    }

    mCompiling = false;
    pMainWindow->onCompileFinished(sourceFile, false);
}

void ExternalCompilerManager::compile(const QString& filepath)
{
    if (mCompiling) {
        logToPanel(tr("A compilation is already in progress."));
        return;
    }

    if (!ensureStarted()) {
        startCompiler();
        if (!ensureStarted()) {
            mLastOutputFile.clear();
            PCompileIssue issue = std::make_shared<CompileIssue>();
            issue->filename = QFileInfo(filepath).absoluteFilePath();
            issue->line = 0;
            issue->column = 0;
            issue->endColumn = 0;
            issue->description = tr("The PascalABC.NET compiler is not available. "
                                    "Check the tooling folder in Compiler options.");
            issue->type = CompileIssueType::Error;
            pMainWindow->onCompileIssue(issue);
            pMainWindow->onCompileFinished(filepath, false);
            return;
        }
    }

    const QFileInfo sourceInfo(filepath);
    const QString outputDirectory = sourceInfo.absolutePath();
    QDir().mkpath(outputDirectory);
    mLastOutputFile.clear();

    QJsonObject request;
    const int id = ++nextRequestId;
    request["id"] = id;
    request["command"] = "compile";
    request["fileName"] = sourceInfo.absoluteFilePath();
    request["outputDirectory"] = outputDirectory;
    request["debug"] = (debugMode != 0);

    pendingRequests.insert(id, sourceInfo.absoluteFilePath());
    currentFileName = sourceInfo.absoluteFilePath();
    mCompiling = true;

    logToPanel(tr("Compiling %1 ...").arg(sourceInfo.fileName()));
    if (!sendRequest(request)) {
        pendingRequests.remove(id);
        mCompiling = false;
        pMainWindow->onCompileFinished(filepath, false);
    }
}

bool ExternalCompilerManager::compiling() const
{
    return mCompiling;
}

QString ExternalCompilerManager::lastOutputFile() const
{
    return mLastOutputFile;
}

void ExternalCompilerManager::scheduleRestart(int msecs)
{
    Q_UNUSED(msecs);
}

void ExternalCompilerManager::logToPanel(const QString& text)
{
    qDebug().noquote() << text;
    if (pMainWindow)
        pMainWindow->logToolsOutput(text);
}

void ExternalCompilerManager::error(const QString& msg)
{
    /*
     * QRegularExpression regex(R"(\[0\]\[(\d+),(\d+)\]\s+((?:[A-Za-z]:)?[^:]+):\s+(.*?)(?=\s*\[\d+\]|$))");
     * QRegularExpressionMatchIterator i = regex.globalMatch(msg);
     * while (i.hasNext()) {
     *     QRegularExpressionMatch match = i.next();
     *     if (match.hasMatch()) {
     *         PCompileIssue issue = std::make_shared<CompileIssue>();
     *         issue->line = match.captured(1).toInt();
     *         issue->column = match.captured(2).toInt();
     *         issue->filename = match.captured(3);
     *         issue->description = match.captured(4);
     *         issue->type = CompileIssueType::Error;
     *         pMainWindow->onCompileIssue(issue);
     *     }
     * }
     */
    Q_UNUSED(msg);
}

/*
 * #include "externalcompilermanager.h"
 *
 * #include <QDebug>
 * #include <QApplication>
 * #include <QMessageBox>
 * #include <QRegularExpression>
 * #include <QStandardPaths>
 * #include <QThread>
 * #include <QFileInfo>
 *
 * #include "mainwindow.h"
 * #include "settings.h"
 *
 * ExternalCompilerManager& ExternalCompilerManager::instance()
 * {
 *     static ExternalCompilerManager instance(nullptr);
 *     return instance;
 * }
 *
 * ExternalCompilerManager::ExternalCompilerManager(QObject* parent)
 *     : QObject(parent),
 *     context(1),
 *     requester(context, zmq::socket_type::req)
 * {
 *     compilerProcess = new QProcess(this);
 *     adapterProcess = new QProcess(this);
 *     requester.connect("tcp://127.0.0.1:5555");
 * }
 *
 * ExternalCompilerManager::~ExternalCompilerManager()
 * {
 *     if (compilerProcess->state() == QProcess::Running) {
 *         compilerProcess->terminate();
 *         compilerProcess->waitForFinished(3000);
 *         if (compilerProcess->state() == QProcess::Running) {
 *             compilerProcess->kill();
 *         }
 *     }
 *
 *     if (adapterProcess->state() == QProcess::Running) {
 *         adapterProcess->terminate();
 *         adapterProcess->waitForFinished(3000);
 *         if (adapterProcess->state() == QProcess::Running) {
 *             adapterProcess->kill();
 *         }
 *     }
 *
 *     requester.close();
 *     context.close();
 * }
 *
 * void ExternalCompilerManager::setDebugMode(int state)
 * {
 *     debugMode = state;
 * }
 *
 * QString ExternalCompilerManager::findAdapter(const QString& exename)
 * {
 *     QStringList possiblePaths = {
 *         QCoreApplication::applicationDirPath() + "/../../" +
 *             QString("%1/share/%2/adapter/").arg(PREFIX).arg(APP_NAME) + exename,
 *         QCoreApplication::applicationDirPath() + "/" + exename,
 *         QCoreApplication::applicationDirPath() + "/adapter/" + exename,
 *         QCoreApplication::applicationDirPath() + "/../adapter/" + exename,
 *         QStandardPaths::findExecutable(exename)
 *     };
 *
 *     for (const QString& path : possiblePaths) {
 *         QFileInfo fi(path);
 *         if (fi.exists() && fi.isFile()) {
 *             qDebug() << "Found adapter at:" << fi.absoluteFilePath();
 *             return fi.absoluteFilePath();
 *         }
 *     }
 *     return QString();
 * }
 *
 * QString ExternalCompilerManager::findPascalABCNET(const QString& exename)
 * {
 *     QStringList possiblePaths = {
 *         QCoreApplication::applicationDirPath() + "/../../" +
 *             QString("%1/share/%2/PascalABCNETLinux").arg(PREFIX).arg(APP_NAME),
 *         QCoreApplication::applicationDirPath() + "/../../../PascalABCNETLinux"
 *     };
 *
 *     for (const QString& path : possiblePaths) {
 *         QFile file(path + "/" + exename);
 *         if (file.exists()) {
 *             return file.fileName();
 *         }
 *     }
 *     return QString();
 * }
 *
 * void ExternalCompilerManager::resetZmqSocket()
 * {
 *     try {
 *         requester.close();
 *         requester = zmq::socket_t(context, zmq::socket_type::req);
 *         requester.connect("tcp://127.0.0.1:5555");
 *         qDebug() << "ZMQ socket recreated and connected";
 *     } catch (const std::exception& e) {
 *         qDebug() << "Failed to reset ZMQ socket:" << e.what();
 *     }
 * }
 *
 * void ExternalCompilerManager::startCompiler()
 * {
 *     QString adapterPath = findAdapter("ConsoleAdapter");
 *     QString monoPath = QStandardPaths::findExecutable("mono");
 *     if (monoPath.isEmpty()) {
 *         qDebug() << "Mono not found!";
 *         return;
 *     }
 *
 *     if (adapterPath.isEmpty()) {
 *         qDebug() << "Adapter not found! Falling back to direct compiler...";
 * #ifdef Q_OS_WINDOWS
 *         QString path_to_pas = "D:\\Sci\\pascalabcnet-zmq\\bin\\pabcnetc.exe";
 *         compilerProcess->setProgram(path_to_pas);
 *         compilerProcess->setProcessChannelMode(QProcess::SeparateChannels);
 *         compilerProcess->setArguments(QStringList() << "/noconsole" << "commandmode");
 * #else
 *         QString path_to_pas = findPascalABCNET("pabcnetc.exe");
 *         compilerProcess->setProgram(monoPath);
 *         compilerProcess->setProcessChannelMode(QProcess::SeparateChannels);
 *         compilerProcess->setArguments(QStringList() << path_to_pas << "/noconsole" << "commandmode");
 * #endif
 *         compilerProcess->start(QProcess::ReadWrite);
 *         if (!compilerProcess->waitForStarted()) {
 *             qDebug() << "Failed to start direct compiler!";
 *         }
 *         return;
 *     }
 *
 *     qDebug() << "Starting native adapter:" << adapterPath;
 *
 *     adapterProcess->setProgram(monoPath);
 *     adapterProcess->setArguments(QStringList() << adapterPath);
 *     adapterProcess->setWorkingDirectory(QFileInfo(adapterPath).absolutePath());
 *     adapterProcess->setProcessChannelMode(QProcess::SeparateChannels);
 *     adapterProcess->start(QProcess::ReadWrite);
 *
 *     if (!adapterProcess->waitForStarted(5000)) {
 *         qDebug() << "Failed to start native adapter!";
 *         return;
 *     }
 *
 *     qDebug() << "Adapter started with PID:" << adapterProcess->processId();
 *     QThread::sleep(2);
 *
 *     if (adapterProcess->state() != QProcess::Running) {
 *         qDebug() << "Adapter crashed after start! Exit code:" << adapterProcess->exitCode();
 *         return;
 *     }
 *
 *     qDebug() << "Adapter startup sequence completed.";
 * }
 *
 * void ExternalCompilerManager::killCompiler()
 * {
 *     if (adapterProcess && adapterProcess->state() == QProcess::Running) {
 *         adapterProcess->terminate();
 *         if (!adapterProcess->waitForFinished(3000)) {
 *             adapterProcess->kill();
 *         }
 *     }
 *
 *     if (compilerProcess && compilerProcess->state() == QProcess::Running) {
 *         compilerProcess->kill();
 *     }
 * }
 *
 * void ExternalCompilerManager::restartCompiler()
 * {
 *     qDebug() << "Restarting compiler...";
 *     killCompiler();
 *     compilerProcess->waitForFinished();
 *     if (adapterProcess) {
 *         adapterProcess->waitForFinished();
 *     }
 *     resetZmqSocket();
 *     startCompiler();
 * }
 *
 * void ExternalCompilerManager::sendMessage(const std::string& message)
 * {
 *     try {
 *
 *         zmq::message_t msg(message.size());
 *         memcpy(msg.data(), message.c_str(), message.size());
 *         requester.send(msg, zmq::send_flags::none);
 *
 *         zmq::pollitem_t items[] = {{static_cast<void*>(requester), 0, ZMQ_POLLIN, 0}};
 *         zmq::poll(items, 1, 15000);
 *
 *         if (items[0].revents & ZMQ_POLLIN) {
 *             zmq::message_t reply;
 *             if (requester.recv(reply)) {
 *                 QString replyMessage = QString::fromStdString(
 *                     std::string(static_cast<char*>(reply.data()), reply.size()));
 *
 *                 pMainWindow->logToolsOutput(replyMessage);
 *                 if (replyMessage.startsWith("100")) {
 *                     pMainWindow->logToolsOutput("COMPILED SUCCESSFULLY!");
 *                 } else {
 *                     error(replyMessage);
 *                 }
 *             } else {
 *                 QMessageBox::warning(pMainWindow, "Error",
 *                                      "Failed to receive response.");
 *             }
 *         } else {
 *             QMessageBox::warning(pMainWindow, "Error",
 *                                  "No response received within the timeout period.");
 *         }
 *     } catch (const std::exception& e) {
 *         QMessageBox::critical(pMainWindow, "Error",
 *                               QString("Communication error: %1").arg(e.what()));
 *     }
 * }
 *
 * void ExternalCompilerManager::error(const QString& msg)
 * {
 *     QRegularExpression regex(R"(\[0\]\[(\d+),(\d+)\]\s+((?:[A-Za-z]:)?[^:]+):\s+(.*?)(?=\s*\[\d+\]|$))");
 *     QRegularExpressionMatchIterator i = regex.globalMatch(msg);
 *     while (i.hasNext()) {
 *         QRegularExpressionMatch match = i.next();
 *         if (match.hasMatch()) {
 *             PCompileIssue issue = std::make_shared<CompileIssue>();
 *             issue->line = match.captured(1).toInt();
 *             issue->column = match.captured(2).toInt();
 *             issue->filename = match.captured(3);
 *             issue->description = match.captured(4);
 *             issue->type = CompileIssueType::Error;
 *             pMainWindow->onCompileIssue(issue);
 *         }
 *     }
 * }
 *
 * void ExternalCompilerManager::compile(const QString& filepath)
 * {
 *     std::string message = "215#5#" + filepath.toStdString();
 *     qDebug() << QString::fromStdString(message);
 *     sendMessage(message);
 *     std::string debugCmd = "212 " + std::to_string(debugMode);
 *     qDebug() << "DebugMode is: " + QString::fromStdString(std::to_string(debugMode));
 *     qDebug() << QString::fromStdString(debugCmd);
 *     sendMessage(debugCmd);
 *     sendMessage("210");
 *     pMainWindow->onCompileFinished(filepath, false);
 * }
 *
 * void ExternalCompilerManager::scheduleRestart(int msecs)
 * {
 *     timer.setInterval(msecs);
 *     connect(&timer, &QTimer::timeout, this, &ExternalCompilerManager::restartCompiler);
 *     timer.start();
 * }
 */
