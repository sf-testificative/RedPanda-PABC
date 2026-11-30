#include "intellisensemanager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>

#include "compiler/externalcompilermanager.h"
#include "editor.h"
#include "mainwindow.h"

namespace {

const char* const LANGUAGE_SERVER_DLL = "PascalABCNet.LanguageServer.dll";

QByteArray frameMessage(const QByteArray& body)
{
    QByteArray header = "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
    return header + body;
}

void writeLspMessage(QProcess* process, const QJsonObject& message)
{
    if (!process || process->state() != QProcess::Running)
        return;
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    process->write(frameMessage(body));
}

QString markupText(const QJsonValue& value)
{
    if (value.isString())
        return value.toString();
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        if (object.contains("value"))
            return object.value("value").toString();
    }
    if (value.isArray()) {
        QStringList parts;
        for (const QJsonValue& item : value.toArray()) {
            const QString text = markupText(item);
            if (!text.isEmpty())
                parts << text;
        }
        return parts.join("\n");
    }
    return QString();
}

} // namespace

IntelliSenseManager::IntelliSenseManager(QObject* parent)
    : QObject{parent}
{
}

IntelliSenseManager& IntelliSenseManager::instance()
{
    static IntelliSenseManager instance(nullptr);
    return instance;
}

void IntelliSenseManager::startIntelli()
{
    lastStartAttempt = QDateTime::currentMSecsSinceEpoch();
    if (intelliProcess && intelliProcess->state() != QProcess::NotRunning)
        return;

    const QString toolingRoot = ExternalCompilerManager::instance().findToolingRoot();
    if (toolingRoot.isEmpty()) {
        logMessage(tr("PascalABC.NET language server was not found. "
                      "Install the .NET 10 tooling into %1/pascalabcnet.")
                   .arg(QString("share/%1").arg(APP_NAME)));
        return;
    }

    const QString dotnet = ExternalCompilerManager::findDotnet();
    if (dotnet.isEmpty()) {
        logMessage(tr("dotnet was not found in PATH. "
                      "The .NET 10 runtime is required for code completion."));
        return;
    }
    if (!ExternalCompilerManager::hasNet10Runtime()) {
        logMessage(tr("The .NET 10 runtime was not found (dotnet --list-runtimes). "
                      "Install it to enable code completion."));
        return;
    }

    if (intelliProcess) {
        QProcess* stale = intelliProcess;
        intelliProcess = nullptr;
        stale->disconnect(this);
        stale->deleteLater();
    }

    intelliProcess = new QProcess(this);
    intelliProcess->setProgram(dotnet);
    intelliProcess->setArguments(QStringList{
        toolingRoot + "/" + LANGUAGE_SERVER_DLL,
        "--stdio",
        "--documentation-language", "ru"
    });
    intelliProcess->setWorkingDirectory(toolingRoot);
    intelliProcess->setProcessChannelMode(QProcess::SeparateChannels);

    connect(intelliProcess, &QProcess::readyReadStandardOutput,
            this, &IntelliSenseManager::processIncoming);
    connect(intelliProcess, &QProcess::readyReadStandardError,
            this, [this]() {
        const QString text = QString::fromUtf8(intelliProcess->readAllStandardError()).trimmed();
        if (!text.isEmpty())
            logMessage(text);
    });
    connect(intelliProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this](int exitCode, QProcess::ExitStatus status) {
        Q_UNUSED(status);
        logMessage(tr("PascalABC.NET language server stopped (exit code %1).").arg(exitCode));
        readBuffer.clear();
        initialized = false;
        initializeSent = false;
        initializeRequestId = -1;
        responses.clear();
        if (intelliProcess) {
            intelliProcess->deleteLater();
            intelliProcess = nullptr;
        }
    });

    logMessage(tr("Starting PascalABC.NET language server: %1").arg(toolingRoot));
    intelliProcess->start(QIODevice::ReadWrite);
    if (!intelliProcess->waitForStarted(5000)) {
        logMessage(tr("Failed to start the PascalABC.NET language server: %1")
                   .arg(intelliProcess->errorString()));
        QProcess* failed = intelliProcess;
        intelliProcess = nullptr;
        failed->disconnect(this);
        failed->deleteLater();
        return;
    }

    QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
                     this, [this]() {
        killIntelli();
    });
}

void IntelliSenseManager::killIntelli()
{
    QProcess* process = intelliProcess;
    if (!process)
        return;

    process->disconnect(this);

    if (process->state() != QProcess::NotRunning) {
        QJsonObject shutdown;
        shutdown["jsonrpc"] = "2.0";
        shutdown["id"] = ++requestId;
        shutdown["method"] = "shutdown";
        writeLspMessage(process, shutdown);
        QJsonObject exit;
        exit["jsonrpc"] = "2.0";
        exit["method"] = "exit";
        writeLspMessage(process, exit);
        process->closeWriteChannel();
        if (!process->waitForFinished(3000)) {
            process->terminate();
            if (!process->waitForFinished(2000))
                process->kill();
        }
    }
    intelliProcess = nullptr;
    process->deleteLater();
    readBuffer.clear();
    responses.clear();
    initialized = false;
    initializeSent = false;
    initializeRequestId = -1;
}

void IntelliSenseManager::restartIntelli()
{
    killIntelli();
    startIntelli();
    connectEvents();
}

void IntelliSenseManager::connectEvents()
{
    initializeLSP();
}

void IntelliSenseManager::initializeLSP()
{
    if (initialized || initializeSent)
        return;
    if (!intelliProcess || intelliProcess->state() != QProcess::Running)
        return;

    initializeSent = true;

    QJsonObject capabilities{
        {"workspace", QJsonObject{{"applyEdit", false}}},
        {"textDocument", QJsonObject{
             {"synchronization", QJsonObject{
                  {"dynamicRegistration", false},
                  {"didSave", true},
                  {"willSave", false},
                  {"willSaveWaitUntil", false}
              }},
             {"completion", QJsonObject{
                  {"dynamicRegistration", false},
                  {"completionItem", QJsonObject{
                       {"snippetSupport", false},
                       {"documentationFormat", QJsonArray() << QStringLiteral("plaintext")}
                   }}
              }},
             {"hover", QJsonObject{
                  {"dynamicRegistration", false},
                  {"contentFormat", QJsonArray() << QStringLiteral("plaintext")}
              }},
             {"signatureHelp", QJsonObject{
                  {"dynamicRegistration", false},
                  {"signatureInformation", QJsonObject{
                       {"documentationFormat", QJsonArray() << QStringLiteral("plaintext")}
                   }}
              }}
         }}
    };

    QJsonObject params;
    params["processId"] = static_cast<int>(QCoreApplication::applicationPid());
    params["clientInfo"] = QJsonObject{{"name", "RedPandaIDE"}};
    params["rootUri"] = QUrl::fromLocalFile(QDir::currentPath()).toString();
    params["capabilities"] = capabilities;

    initializeRequestId = ++requestId;
    QJsonObject request;
    request["jsonrpc"] = "2.0";
    request["id"] = initializeRequestId;
    request["method"] = "initialize";
    request["params"] = params;
    sendMessage(request);
}

bool IntelliSenseManager::ensureInitialized(int timeoutMs)
{
    if (initialized)
        return true;
    if (!intelliProcess || intelliProcess->state() != QProcess::Running) {
        if (QDateTime::currentMSecsSinceEpoch() - lastStartAttempt > 10000) {
            startIntelli();
            if (intelliProcess && intelliProcess->state() == QProcess::Running)
                initializeLSP();
        }
    }
    if (!intelliProcess || intelliProcess->state() != QProcess::Running)
        return false;
    if (!initializeSent)
        initializeLSP();

    QElapsedTimer timer;
    timer.start();
    while (!initialized && timer.elapsed() < timeoutMs
           && intelliProcess && intelliProcess->state() == QProcess::Running) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return initialized;
}

void IntelliSenseManager::sendMessage(const QJsonObject& message)
{
    writeLspMessage(intelliProcess, message);
}

void IntelliSenseManager::sendNotification(const QString& method,
                                           const QJsonObject& params)
{
    if (!initialized)
        return;

    QJsonObject message;
    message["jsonrpc"] = "2.0";
    message["method"] = method;
    message["params"] = params;
    sendMessage(message);
}

void IntelliSenseManager::flushPendingNotifications()
{
    for (auto it = documentTexts.constBegin(); it != documentTexts.constEnd(); ++it) {
        const QString& uri = it.key();
        QJsonObject textDocument{
            {"uri", uri},
            {"languageId", "pas"},
            {"version", documentVersions.value(uri, 0)},
            {"text", it.value()}
        };
        QJsonObject params{{"textDocument", textDocument}};
        QJsonObject message;
        message["jsonrpc"] = "2.0";
        message["method"] = "textDocument/didOpen";
        message["params"] = params;
        sendMessage(message);
    }
}

QString IntelliSenseManager::uriForFile(const QString& filename) const
{
    return QUrl::fromLocalFile(QFileInfo(filename).absoluteFilePath()).toString();
}

void IntelliSenseManager::processIncoming()
{
    if (!intelliProcess)
        return;
    readBuffer.append(intelliProcess->readAllStandardOutput());

    while (true) {
        const int headerEnd = readBuffer.indexOf("\r\n\r\n");
        if (headerEnd < 0)
            break;

        int contentLength = -1;
        const QByteArray header = readBuffer.left(headerEnd);
        for (const QByteArray& line : header.split('\n')) {
            const QByteArray trimmed = line.trimmed();
            if (trimmed.toLower().startsWith("content-length:")) {
                contentLength = trimmed.mid(trimmed.indexOf(':') + 1).trimmed().toInt();
                break;
            }
        }

        if (contentLength < 0) {
            readBuffer.remove(0, headerEnd + 4);
            continue;
        }

        const int messageStart = headerEnd + 4;
        if (readBuffer.size() < messageStart + contentLength)
            break;

        const QByteArray body = readBuffer.mid(messageStart, contentLength);
        readBuffer.remove(0, messageStart + contentLength);

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            logMessage(tr("Invalid message from the PascalABC.NET language server: %1")
                       .arg(parseError.errorString()));
            continue;
        }
        dispatchMessage(document.object());
    }
}

void IntelliSenseManager::dispatchMessage(const QJsonObject& message)
{
    const bool hasId = message.contains("id");
    const bool isResponse = hasId
            && (message.contains("result") || message.contains("error"));

    if (isResponse) {
        const int id = message.value("id").toInt(-1);
        if (id == initializeRequestId) {
            if (message.contains("error")) {
                logMessage(tr("PascalABC.NET language server initialization failed: %1")
                           .arg(message.value("error").toObject()
                                .value("message").toString()));
                initializeSent = false;
                initializeRequestId = -1;
                return;
            }
            initialized = true;
            sendNotification("initialized", QJsonObject());
            flushPendingNotifications();
            return;
        }

        responses.insert(id, message);
        if (id == waitingId && waitLoop)
            waitLoop->quit();
        return;
    }

    if (!message.contains("method"))
        return;

    const QString method = message.value("method").toString();
    if (method == "window/logMessage" || method == "window/showMessage") {
        const QJsonObject params = message.value("params").toObject();
        const QString text = params.value("message").toString();
        if (!text.isEmpty())
            logMessage(text);
        return;
    }

    if (hasId) {
        QJsonObject reply;
        reply["jsonrpc"] = "2.0";
        reply["id"] = message.value("id");
        reply["result"] = QJsonValue::Null;
        sendMessage(reply);
    }
}

void IntelliSenseManager::didOpen(const QString& filename, Editor* editor)
{
    if (!filename.endsWith(".pas", Qt::CaseInsensitive))
        return;
    if (!editor)
        return;

    const QString uri = uriForFile(filename);
    documentVersions[uri] = 0;
    documentTexts[uri] = editor->text();

    if (!initialized)
        return;

    QJsonObject textDocument{
        {"uri", uri},
        {"languageId", "pas"},
        {"version", 0},
        {"text", editor->text()}
    };
    sendNotification("textDocument/didOpen", QJsonObject{{"textDocument", textDocument}});
}

void IntelliSenseManager::didClose(const QString& filename)
{
    if (!filename.endsWith(".pas", Qt::CaseInsensitive))
        return;
    const QString uri = uriForFile(filename);
    documentTexts.remove(uri);
    documentVersions.remove(uri);

    if (!initialized)
        return;
    QJsonObject textDocument{{"uri", uri}};
    sendNotification("textDocument/didClose", QJsonObject{{"textDocument", textDocument}});
}

void IntelliSenseManager::didChange(const QString& filename, const QString& fulltext)
{
    if (!filename.endsWith(".pas", Qt::CaseInsensitive))
        return;

    const QString uri = uriForFile(filename);
    if (documentTexts.value(uri) == fulltext)
        return;

    if (!documentTexts.contains(uri)) {
        documentTexts[uri] = fulltext;
        documentVersions[uri] = 0;
        return;
    }

    documentTexts[uri] = fulltext;
    const int version = ++documentVersions[uri];
    if (!initialized)
        return;

    QJsonObject textDocument{
        {"uri", uri},
        {"version", version}
    };
    QJsonArray contentChanges{
        QJsonObject{{"text", fulltext}}
    };
    sendNotification("textDocument/didChange", QJsonObject{
        {"textDocument", textDocument},
        {"contentChanges", contentChanges}
    });
}

void IntelliSenseManager::didSave(const QString& filename)
{
    if (!filename.endsWith(".pas", Qt::CaseInsensitive))
        return;
    if (!initialized)
        return;
    const QString uri = uriForFile(filename);
    sendNotification("textDocument/didSave", QJsonObject{
        {"textDocument", QJsonObject{{"uri", uri}}}
    });
}

QJsonObject IntelliSenseManager::sendRequestSync(const QString& method,
                                                 const QJsonObject& params,
                                                 int timeoutMs)
{
    if (requestInProgress)
        return QJsonObject();

    requestInProgress = true;
    if (!ensureInitialized(timeoutMs)) {
        requestInProgress = false;
        return QJsonObject();
    }

    const int id = ++requestId;

    QJsonObject request;
    request["jsonrpc"] = "2.0";
    request["id"] = id;
    request["method"] = method;
    request["params"] = params;
    sendMessage(request);

    responses.remove(id);
    waitingId = id;

    QEventLoop loop;
    waitLoop = &loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    waitLoop = nullptr;
    waitingId = -1;
    requestInProgress = false;

    QJsonObject response = responses.take(id);
    if (response.isEmpty())
        logMessage(tr("The PascalABC.NET language server did not answer \"%1\" in time.").arg(method));
    return response;
}

QVector<IntelliCompletionItem> IntelliSenseManager::completion(
        const QSynedit::BufferCoord& pos, const QString& filename)
{
    QVector<IntelliCompletionItem> result;

    QJsonObject params{
        {"textDocument", QJsonObject{{"uri", uriForFile(filename)}}},
        {"position", QJsonObject{
             {"line", std::max(0, pos.line - 1)},
             {"character", std::max(0, pos.ch - 1)}
         }}
    };

    const QJsonObject response = sendRequestSync("textDocument/completion", params, 5000);
    if (response.isEmpty() || response.contains("error"))
        return result;

    const QJsonValue value = response.value("result");
    QJsonArray items;
    if (value.isArray())
        items = value.toArray();
    else if (value.isObject())
        items = value.toObject().value("items").toArray();

    result.reserve(items.size());
    for (const QJsonValue& itemValue : items) {
        if (!itemValue.isObject())
            continue;
        const QJsonObject item = itemValue.toObject();
        IntelliCompletionItem entry;
        entry.label = item.value("label").toString();
        if (entry.label.isEmpty())
            continue;
        entry.insertText = item.value("insertText").toString(entry.label);
        entry.detail = item.value("detail").toString();
        entry.documentation = markupText(item.value("documentation"));
        entry.kind = item.value("kind").toInt(0);
        result.append(entry);
    }
    return result;
}

QString IntelliSenseManager::hover(const QSynedit::BufferCoord& pos,
                                   const QString& filename)
{
    QJsonObject params{
        {"textDocument", QJsonObject{{"uri", uriForFile(filename)}}},
        {"position", QJsonObject{
             {"line", std::max(0, pos.line - 1)},
             {"character", std::max(0, pos.ch - 1)}
         }}
    };

    const QJsonObject response = sendRequestSync("textDocument/hover", params, 3000);
    if (response.isEmpty() || response.contains("error"))
        return QString();

    const QJsonValue resultValue = response.value("result");
    if (resultValue.isNull() || resultValue.isUndefined())
        return QString();
    if (resultValue.isObject())
        return markupText(resultValue.toObject().value("contents"));
    return markupText(resultValue);
}

void IntelliSenseManager::logMessage(const QString& text)
{
    qDebug().noquote() << text;
    if (pMainWindow)
        pMainWindow->logToolsOutput(text);
}

/*
 * #include "intellisensemanager.h"
 * #include <QJsonDocument>
 * #include <QJsonObject>
 * #include <QCoreApplication>
 * #include <QJsonArray>
 * #include <zmq.hpp>
 * #include "qsynedit/qsynedit.h"
 * #include "editor.h"
 * #include "compiler/externalcompilermanager.h"
 *
 * IntelliSenseManager::IntelliSenseManager(QObject *parent)
 *     : QObject{parent}, requestId(0), context(1),
 *     requester(context, zmq::socket_type::req)
 * {
 *     intelliProcess = new QProcess(this);
 *     requester.connect("tcp://127.0.0.1:5557");
 *     requester.set(zmq::sockopt::reconnect_ivl, 100);    // 100ms between retries
 *     requester.set(zmq::sockopt::reconnect_ivl_max, 5000); // Max 5s delay
 * }
 *
 * IntelliSenseManager& IntelliSenseManager::instance()
 * {
 *     static IntelliSenseManager instance(nullptr);
 *     return instance;
 * }
 *
 * void IntelliSenseManager::connectEvents() {
 *     initializeLSP("");
 * }
 *
 * void IntelliSenseManager::initializeLSP(const QString& filename) {
 *     QJsonObject lspParams;
 *     lspParams["processId"] = static_cast<int>(QCoreApplication::applicationPid());
 *
 *     //QString canonicalPath = QFileInfo(filename).canonicalFilePath();
 *     //QUrl rootUrl = QUrl::fromLocalFile(canonicalPath.isEmpty() ? filename : canonicalPath);
 *     QString canonicalPath = QFileInfo(filename).absoluteFilePath();
 *     QUrl rootUrl = QUrl::fromLocalFile(canonicalPath);
 *     lspParams["rootUri"] = rootUrl.toString();
 *
 *     // Define capabilities
 *     QJsonObject synchronization{
 *         {"didSave", true},
 *         {"willSave", true},
 *         {"willSaveWaitUntil", false}
 *     };
 *
 *     QJsonObject completionItem{
 *         {"snippetSupport", true}
 *     };
 *
 *     QJsonObject textDocument{
 *         {"synchronization", synchronization},
 *         {"completion", QJsonObject{{"completionItem", completionItem}}}
 *     };
 *
 *     QJsonObject capabilities{
 *         {"workspace", QJsonObject{{"applyEdit", true}}},
 *         {"textDocument", textDocument}
 *     };
 *
 *     lspParams["capabilities"] = capabilities;
 *
 *     QJsonObject resultJSON{
 *         {"jsonrpc", "2.0"},
 *         {"id", requestId++},
 *         {"method", "initialize"},
 *         {"params", lspParams}
 *     };
 *
 *     sendMessage(QJsonDocument(resultJSON).toJson(QJsonDocument::Compact).toStdString());
 * }
 *
 * QStringList IntelliSenseManager::callIntelli(const QSynedit::BufferCoord& pos, const QString& filename, const QString& request_type) {
 *     QJsonObject lspPosition{
 *         {"line", pos.line - 1},
 *         {"character", pos.ch - 1}
 *     };
 *
 *     //QString canonicalPath = QFileInfo(filename).canonicalFilePath();
 *     //QJsonObject textDocument{
 *     //    {"uri", QUrl::fromLocalFile(canonicalPath.isEmpty() ? filename : canonicalPath).toString()}
 *     //};
 *     QString canonicalPath = QFileInfo(filename).absoluteFilePath();
 *     QJsonObject textDocument{
 *         {"uri", QUrl::fromLocalFile(canonicalPath).toString()}
 *     };
 *
 *     QJsonObject resultJSON{
 *         {"jsonrpc", "2.0"},
 *         {"id", requestId++},
 *         {"method", "textDocument/" + request_type},
 *         {"params", QJsonObject{
 *                        {"textDocument", textDocument},
 *                        {"position", lspPosition}
 *                    }}
 *     };
 *
 *     QString data = QJsonDocument(resultJSON).toJson(QJsonDocument::Compact);
 *     QString result = sendMessage(data.toStdString());
 *
 *     if (request_type == "hover") {
 *         return QStringList() << QJsonDocument::fromJson(result.toUtf8()).object()["result"].toObject()["contents"].toObject()["value"].toString();
 *     } else if (request_type == "completion") {
 *         QStringList res;
 *         QJsonArray resultArray = QJsonDocument::fromJson(result.toUtf8()).object()["result"].toArray();
 *
 *         for (const QJsonValue& item : resultArray) {
 *             if (item.isObject() && item.toObject().contains("label")) {
 *                 res << item.toObject()["label"].toString();
 *             }
 *         }
 *         return res;
 *     }
 *     return QStringList() << "Nothing really happened.";
 * }
 *
 * void IntelliSenseManager::didChange(const QString& filename, const QString& fulltext) {
 *     if (!documentVersions.contains(filename)) {
 *         documentVersions[filename] = 0;
 *     }
 *
 *     QJsonObject message{
 *         {"jsonrpc", "2.0"},
 *         {"method", "textDocument/didChange"},
 *         {"params", QJsonObject{
 *                         {"textDocument", QJsonObject{
 *                                              //{"uri", [&](){
 *                                              //    QString cp = QFileInfo(filename).canonicalFilePath();
 *                                              //    return QUrl::fromLocalFile(cp.isEmpty() ? filename : cp).toString();
 *                                              //}()},
 *                                              {"uri", QUrl::fromLocalFile(QFileInfo(filename).absoluteFilePath()).toString()},
 *                                             {"version", ++documentVersions[filename]}
 *                                         }},
 *                        {"contentChanges", QJsonArray{
 *                                               QJsonObject{{"text", fulltext}}
 *                                           }}
 *                    }}
 *     };
 *
 *     sendMessage(QJsonDocument(message).toJson(QJsonDocument::Compact).toStdString());
 * }
 *
 * void IntelliSenseManager::startIntelli() {
 * #ifdef Q_OS_WINDOWS
 *     QString path_to_pas = QCoreApplication::applicationDirPath() + "\\..\\PascalABCNETLinux\\LSPProxy\\TestIntelli.exe";
 *     intelliProcess->setProgram(path_to_pas);
 *     intelliProcess->setProcessChannelMode(QProcess::SeparateChannels);
 *     intelliProcess->setArguments(QStringList() << "/noconsole" << "commandmode");
 * #else
 *     QString path_to_mono = "mono";
 *     intelliProcess->setProgram(path_to_mono);
 *     QString path_to_pas = ExternalCompilerManager::instance().findPascalABCNET("LSPProxy/TestIntelli.exe");
 *     intelliProcess->setArguments(QStringList() << path_to_pas);
 * #endif
 *
 *     intelliProcess->start();
 *     QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [this]() {
 *         if (intelliProcess->state() == QProcess::Running) {
 *             intelliProcess->terminate();
 *         }});
 *
 *     if (!intelliProcess->waitForStarted()) {
 *         qDebug() << "Failed to start process!";
 *     } else {
 *         qDebug() << "INTELLISENSE Process started successfully.";
 *     }
 * }
 *
 * void IntelliSenseManager::didOpen(const QString& filename, Editor* editor) {
 *     QString canonicalPath = QFileInfo(filename).absoluteFilePath();
 *     if (QFileInfo::exists(canonicalPath))
 *         editor->setFilename(canonicalPath);
 *     QUrl fileUrl = QUrl::fromLocalFile(canonicalPath);
 *
 *     QJsonObject textDocument{
 *         {"uri", fileUrl.toString()},
 *         {"languageId", "pas"},
 *         {"version", 0},
 *         {"text", editor->text()}
 *     };
 *
 *     QJsonObject resultJSON{
 *         {"jsonrpc", "2.0"},
 *         {"method", "textDocument/didOpen"},
 *         {"params", QJsonObject{{"textDocument", textDocument}}}
 *     };
 *
 *     sendMessage(QJsonDocument(resultJSON).toJson(QJsonDocument::Compact).toStdString());
 *
 *     connect(editor, &QSynedit::QSynEdit::changeForIntelli, this, [this, filename](const QString& text) {
 *         didChange(filename, text);
 *     });
 * }
 *
 * QString IntelliSenseManager::sendMessage(const std::string& message) {
 *     try {
 *         zmq::message_t msg(message.size());
 *         memcpy(msg.data(), message.c_str(), message.size());
 *         requester.send(msg, zmq::send_flags::none);
 *
 *         zmq::pollitem_t items[] = {{static_cast<void*>(requester), 0, ZMQ_POLLIN, 0}};
 *         zmq::poll(items, 1, 10000);
 *
 *         if (items[0].revents & ZMQ_POLLIN) {
 *             zmq::message_t reply;
 *             if (requester.recv(reply)) {
 *                 std::string replyMessage(static_cast<char*>(reply.data()), reply.size());
 *                 return QString::fromStdString(replyMessage);
 *             }
 *         }
 *     } catch (...) {
 *         qDebug() << "Unknown error occured!";
 *     }
 *     return "";
 * }
 */
