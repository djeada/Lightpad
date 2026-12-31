#include "lspclient.h"
#include "../core/logging/logger.h"
#include "../core/serverprocess.h"

#include <QDir>
#include <QJsonDocument>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <utility>

LspClient::LspClient(QObject *parent)
    : QObject(parent), m_process(nullptr), m_state(State::Disconnected),
      m_nextRequestId(1) {}

LspClient::~LspClient() {
  blockSignals(true);
  stop();
  // Keep the response handler alive long enough to finish the shutdown
  // handshake when no further event loop iteration is guaranteed.
  if (m_process && m_process->state() != QProcess::NotRunning)
    m_process->waitForFinished(200);
}

QString LspClient::program() const {
  return m_process ? m_process->program() : QString();
}

bool LspClient::start(const QString &program, const QStringList &arguments,
                      const QString &workingDirectory,
                      const QProcessEnvironment &environment) {
  if (m_process) {
    LOG_WARNING("LSP client already started");
    return false;
  }

  m_buffer.clear();
  m_capabilities = {};
  m_process = new ServerProcess(this);
  m_process->setProgram(program);
  m_process->setArguments(arguments);
  m_process->setWorkingDirectory(workingDirectory);
  m_process->setProcessEnvironment(environment);

  connect(m_process, &QProcess::readyReadStandardOutput, this,
          &LspClient::onReadyReadStandardOutput);
  connect(m_process, &QProcess::readyReadStandardError, this,
          &LspClient::onReadyReadStandardError);
  connect(m_process, &QProcess::errorOccurred, this,
          &LspClient::onProcessError);
  connect(m_process,
          QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          &LspClient::onProcessFinished);

  connect(m_process, &QProcess::started, this, [this]() {
    LOG_INFO(QString("LSP server started"));
    if (m_state == State::Connecting)
      doInitialize();
  });

  setState(State::Connecting);
  m_process->start();

  LOG_INFO(QString("Starting LSP server: %1").arg(program));
  return true;
}

void LspClient::stop() {
  if (!m_process || m_state == State::ShuttingDown)
    return;

  setState(State::ShuttingDown);
  sendTracked("shutdown", {});
  // The timer belongs to this process. A restarted client may already be
  // talking to a different server when the deadline expires.
  QTimer::singleShot(3000, m_process, &ServerProcess::terminateWithTimeout);
}

LspClient::State LspClient::state() const { return m_state; }

bool LspClient::isReady() const { return m_state == State::Ready; }

void LspClient::didOpen(const QString &uri, const QString &languageId,
                        int version, const QString &text) {
  QJsonObject textDocument;
  textDocument["uri"] = uri;
  textDocument["languageId"] = languageId;
  textDocument["version"] = version;
  textDocument["text"] = text;

  QJsonObject params;
  params["textDocument"] = textDocument;

  if (m_capabilities.textDocumentSyncKind == 2)
    m_serverTexts[uri] = text;
  sendNotification("textDocument/didOpen", params);
}

void LspClient::didChange(const QString &uri, int version,
                          const QString &text) {
  QJsonObject textDocument;
  textDocument["uri"] = uri;
  textDocument["version"] = version;

  QJsonArray contentChanges;
  const auto known = m_serverTexts.find(uri);
  // A lone carriage return also ends a line for the server, but not for us.
  if (known != m_serverTexts.end() && !text.contains('\r') &&
      !known->contains('\r'))
    contentChanges.append(contentChange(*known, text));
  else
    contentChanges.append(QJsonObject{{"text", text}});
  if (known != m_serverTexts.end())
    *known = text;

  QJsonObject params;
  params["textDocument"] = textDocument;
  params["contentChanges"] = contentChanges;

  sendNotification("textDocument/didChange", params);
}

QJsonObject LspClient::contentChange(const QString &before,
                                     const QString &after) {
  const int oldSize = int(before.size());
  const int newSize = int(after.size());
  const int shorter = qMin(oldSize, newSize);
  const QChar *a = before.constData();
  const QChar *b = after.constData();
  int start = 0;
  while (start < shorter && a[start] == b[start])
    ++start;
  int same = 0;
  while (same < shorter - start &&
         a[oldSize - 1 - same] == b[newSize - 1 - same])
    ++same;
  // Do not cut a character that takes two units in half.
  if (start > 0 && a[start - 1].isHighSurrogate())
    --start;
  if (same > 0 && a[oldSize - same].isLowSurrogate())
    --same;

  LspPosition position{0, 0};
  const auto advance = [&](int from, int to) {
    for (int i = from; i < to; ++i) {
      if (a[i] == '\n') {
        ++position.line;
        position.character = 0;
      } else {
        ++position.character;
      }
    }
  };
  LspRange range;
  advance(0, start);
  range.start = position;
  advance(start, oldSize - same);
  range.end = position;
  return {{"range", range.toJson()},
          {"text", after.mid(start, newSize - same - start)}};
}

void LspClient::didSave(const QString &uri) {
  QJsonObject textDocument;
  textDocument["uri"] = uri;

  QJsonObject params;
  params["textDocument"] = textDocument;

  sendNotification("textDocument/didSave", params);
}

void LspClient::didClose(const QString &uri) {
  QJsonObject textDocument;
  textDocument["uri"] = uri;

  QJsonObject params;
  params["textDocument"] = textDocument;

  m_serverTexts.remove(uri);
  sendNotification("textDocument/didClose", params);
}

QJsonObject LspClient::positionParams(const QString &uri,
                                      LspPosition position) {
  return {{"textDocument", QJsonObject{{"uri", uri}}},
          {"position", position.toJson()}};
}

int LspClient::sendTracked(const QString &method, const QJsonObject &params) {
  const int id = m_nextRequestId++;
  m_pendingRequests[id] = method;
  sendRequest(method, params, id);
  return id;
}

int LspClient::request(const QString &method, const QJsonObject &params,
                       QObject *context, Reply done) {
  if (!isReady())
    return -1;
  const int id = m_nextRequestId++;
  m_pendingRequests[id] = method;
  m_callbacks[id] = {context, std::move(done)};
  sendRequest(method, params, id);
  return id;
}

int LspClient::prepareHierarchy(bool types, const QString &uri,
                                LspPosition position, QObject *context,
                                Reply done) {
  return request(types ? "textDocument/prepareTypeHierarchy"
                       : "textDocument/prepareCallHierarchy",
                 positionParams(uri, position), context, std::move(done));
}

int LspClient::requestHierarchy(bool types, bool outgoing,
                                const QJsonObject &item, QObject *context,
                                Reply done) {
  const QString method =
      types ? (outgoing ? "typeHierarchy/subtypes" : "typeHierarchy/supertypes")
            : (outgoing ? "callHierarchy/outgoingCalls"
                        : "callHierarchy/incomingCalls");
  return request(method, {{"item", item}}, context, std::move(done));
}

void LspClient::cancelRequest(int id) {
  if (!m_callbacks.remove(id))
    return;
  m_pendingRequests.remove(id);
  sendNotification("$/cancelRequest", QJsonObject{{"id", id}});
}

int LspClient::requestCompletion(const QString &uri, LspPosition position) {
  cancelPendingCompletionRequest();
  m_pendingCompletionRequestId =
      sendTracked("textDocument/completion", positionParams(uri, position));
  return m_pendingCompletionRequestId;
}

void LspClient::cancelPendingCompletionRequest() {
  if (m_pendingCompletionRequestId > 0) {

    QJsonObject params;
    params["id"] = m_pendingCompletionRequestId;
    sendNotification("$/cancelRequest", params);

    m_pendingRequests.remove(m_pendingCompletionRequestId);
    m_pendingCompletionRequestId = -1;
  }
}

int LspClient::requestHover(const QString &uri, LspPosition position) {
  return sendTracked("textDocument/hover", positionParams(uri, position));
}

int LspClient::requestDefinition(const QString &uri, LspPosition position) {
  return sendTracked("textDocument/definition", positionParams(uri, position));
}

int LspClient::requestRename(const QString &uri, LspPosition position,
                             const QString &newName) {
  QJsonObject params = positionParams(uri, position);
  params["newName"] = newName;
  return sendTracked("textDocument/rename", params);
}

int LspClient::requestDeclaration(const QString &uri, LspPosition position) {
  return sendTracked("textDocument/declaration", positionParams(uri, position));
}

int LspClient::requestTypeDefinition(const QString &uri, LspPosition position) {
  return sendTracked("textDocument/typeDefinition",
                     positionParams(uri, position));
}

void LspClient::setRootUri(const QString &rootUri) { m_rootUri = rootUri; }

int LspClient::requestDocumentContent(const QString &uri) {
  const QString scheme = QUrl(uri).scheme();
  QString method;
  if (m_capabilities.documentContentSchemes.contains(scheme)) {
    method = "workspace/textDocumentContent";
  } else if (scheme == "jdt") {
    method = "java/classFileContents";
  } else {
    return -1;
  }
  const int id = m_nextRequestId++;
  m_pendingRequests[id] = method;
  m_pendingContentUris[id] = uri;
  sendRequest(method, QJsonObject{{"uri", uri}}, id);
  return id;
}

void LspClient::setConfiguration(const QJsonObject &configuration) {
  m_configuration = configuration;
  if (isReady()) {
    sendNotification("workspace/didChangeConfiguration",
                     QJsonObject{{"settings", m_configuration}});
  }
}

void LspClient::setInitializationOptions(const QJsonObject &options) {
  m_initializationOptions = options;
}

const LspServerCapabilities &LspClient::serverCapabilities() const {
  return m_capabilities;
}

bool LspClient::supportsCapability(const QString &capability) const {
  static const QMap<QString, bool LspServerCapabilities::*> capMap = {
      {"hover", &LspServerCapabilities::hoverProvider},
      {"completion", &LspServerCapabilities::completionProvider},
      {"definition", &LspServerCapabilities::definitionProvider},
      {"declaration", &LspServerCapabilities::declarationProvider},
      {"typeDefinition", &LspServerCapabilities::typeDefinitionProvider},
      {"callHierarchy", &LspServerCapabilities::callHierarchyProvider},
      {"typeHierarchy", &LspServerCapabilities::typeHierarchyProvider},
      {"references", &LspServerCapabilities::referencesProvider},
      {"rename", &LspServerCapabilities::renameProvider},
      {"documentSymbol", &LspServerCapabilities::documentSymbolProvider},
      {"workspaceSymbol", &LspServerCapabilities::workspaceSymbolProvider},
      {"signatureHelp", &LspServerCapabilities::signatureHelpProvider},
      {"formatting", &LspServerCapabilities::documentFormattingProvider},
      {"codeAction", &LspServerCapabilities::codeActionProvider},
      {"semanticTokens", &LspServerCapabilities::semanticTokensProvider},
      {"documentHighlight", &LspServerCapabilities::documentHighlightProvider},
      {"inlayHint", &LspServerCapabilities::inlayHintProvider},
  };

  auto it = capMap.find(capability);
  if (it != capMap.end()) {
    return m_capabilities.*it.value();
  }
  return false;
}

void LspClient::sendRequest(const QString &method, const QJsonObject &params,
                            int id) {
  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["id"] = id;
  message["method"] = method;
  if (!params.isEmpty()) {
    message["params"] = params;
  }

  if (!m_process) {
    LOG_WARNING("LSP: Cannot send request, process not started");
    return;
  }

  writeMessage(message);

  LOG_DEBUG(QString("LSP request: %1 (id=%2)").arg(method).arg(id));
}

void LspClient::sendNotification(const QString &method,
                                 const QJsonObject &params) {
  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["method"] = method;
  if (!params.isEmpty()) {
    message["params"] = params;
  }

  if (!m_process) {
    LOG_WARNING("LSP: Cannot send notification, process not started");
    return;
  }

  writeMessage(message);

  LOG_DEBUG(QString("LSP notification: %1").arg(method));
}

void LspClient::sendResponse(const QJsonValue &id, const QJsonValue &result) {
  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["id"] = id;
  message["result"] = result;
  writeMessage(message);
}

void LspClient::sendErrorResponse(const QJsonValue &id, int code,
                                  const QString &errorMessage) {
  QJsonObject errorObj;
  errorObj["code"] = code;
  errorObj["message"] = errorMessage;

  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["id"] = id;
  message["error"] = errorObj;
  writeMessage(message);
}

void LspClient::writeMessage(const QJsonObject &message) {
  if (!m_process) {
    return;
  }

  const QByteArray content =
      QJsonDocument(message).toJson(QJsonDocument::Compact);
  const QByteArray header = QByteArray("Content-Length: ") +
                            QByteArray::number(content.size()) + "\r\n\r\n";
  m_process->write(header);
  m_process->write(content);
}

QList<QByteArray> LspClient::extractMessages(QByteArray &buffer,
                                             int maxMessages) {
  QList<QByteArray> messages;

  while (messages.size() < maxMessages) {
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd == -1) {
      break;
    }

    const QByteArray header = buffer.left(headerEnd);
    int contentLength = -1;

    const QList<QByteArray> lines = header.split('\n');
    for (const QByteArray &line : lines) {
      const QByteArray trimmed = line.trimmed();
      if (trimmed.toLower().startsWith("content-length:")) {
        bool ok = false;
        const int parsed = trimmed.mid(15).trimmed().toInt(&ok);
        if (ok) {
          contentLength = parsed;
        }
        break;
      }
    }

    if (contentLength < 0) {
      buffer = buffer.mid(headerEnd + 4);
      messages.append(QByteArray());
      continue;
    }

    const int messageStart = headerEnd + 4;
    const int messageEnd = messageStart + contentLength;

    if (buffer.size() < messageEnd) {
      break;
    }

    messages.append(buffer.mid(messageStart, contentLength));
    buffer = buffer.mid(messageEnd);
  }

  return messages;
}

void LspClient::onReadyReadStandardOutput() {
  if (!m_process) {
    return;
  }
  m_buffer += m_process->readAllStandardOutput();

  constexpr int batchSize = 100;
  QList<QByteArray> messages;
  do {
    messages = extractMessages(m_buffer, batchSize);
    for (const QByteArray &content : messages) {
      if (content.isEmpty()) {
        LOG_WARNING("LSP message without Content-Length, skipping header");
        continue;
      }

      QJsonParseError parseError;
      QJsonDocument doc = QJsonDocument::fromJson(content, &parseError);

      if (parseError.error != QJsonParseError::NoError) {
        LOG_ERROR(QString("Failed to parse LSP message: %1")
                      .arg(parseError.errorString()));
        continue;
      }

      handleMessage(doc.object());
    }
  } while (messages.size() == batchSize);
}

void LspClient::onReadyReadStandardError() {
  QString stderrText = QString::fromUtf8(m_process->readAllStandardError());
  LOG_DEBUG(QString("LSP stderr: %1").arg(stderrText.trimmed()));
  m_lastErrorOutput = (m_lastErrorOutput + stderrText).right(2000);
}

void LspClient::onProcessError(QProcess::ProcessError processError) {
  QString errorMsg = m_process ? m_process->errorString() : "Unknown error";
  if (m_process && processError == QProcess::FailedToStart) {
    errorMsg = QString("Could not start '%1' (%2). Install the language server "
                       "or change its command in the language server settings.")
                   .arg(m_process->program(), errorMsg);
    // FailedToStart is not followed by finished(). Allow another start.
    m_process->deleteLater();
    m_process = nullptr;
    failPendingRequests(errorMsg);
  }
  if (m_state == State::ShuttingDown) {
    if (!m_process)
      setState(State::Disconnected);
    return;
  }
  LOG_ERROR(QString("LSP process error: %1").arg(errorMsg));

  emit error(errorMsg);
  setState(State::Error);
}

void LspClient::onProcessFinished(int exitCode,
                                  QProcess::ExitStatus exitStatus) {
  Q_UNUSED(exitStatus);
  LOG_INFO(QString("LSP server exited with code: %1").arg(exitCode));

  // A server that never got going usually says why.
  if (m_state == State::Connecting || m_state == State::Initializing) {
    if (m_process)
      onReadyReadStandardError();
    QString reason = m_lastErrorOutput.trimmed().section('\n', 0, 0).left(300);
    if (reason.contains("Unknown binary 'rust-analyzer'"))
      reason = tr("rust-analyzer is not installed for the active Rust "
                  "toolchain. Run: rustup component add rust-analyzer");
    if (!reason.isEmpty())
      emit error(reason);
  }

  if (m_process) {
    m_process->deleteLater();
    m_process = nullptr;
  }

  failPendingRequests(
      QString("Language server exited with code %1").arg(exitCode));
  setState(State::Disconnected);
}

void LspClient::failPendingRequests(const QString &message) {
  const QMap<int, QString> pending = m_pendingRequests;
  const QMap<int, Callback> callbacks = std::exchange(m_callbacks, {});
  m_serverTexts.clear();
  m_pendingRequests.clear();
  m_pendingContentUris.clear();
  m_pendingCompletionRequestId = -1;
  for (auto it = pending.constBegin(); it != pending.constEnd(); ++it) {
    emit requestFailed(it.key(), it.value(), message);
  }
  for (const Callback &callback : callbacks) {
    if (callback.context)
      callback.done({}, message);
  }
}

void LspClient::handleMessage(const QJsonObject &message) {
  if (message.contains("id")) {

    if (message.contains("method")) {
      handleServerRequest(message["id"], message["method"].toString(),
                          message["params"]);
    } else {

      handleResponse(message["id"].toInt(), message["result"],
                     message["error"]);
    }
  } else if (message.contains("method")) {

    handleNotification(message["method"].toString(),
                       message["params"].toObject());
  }
}

void LspClient::handleServerRequest(const QJsonValue &id, const QString &method,
                                    const QJsonValue &params) {
  LOG_DEBUG(QString("LSP server request: %1").arg(method));

  if (method == "workspace/configuration") {
    QJsonArray results;
    const QJsonArray items = params.toObject()["items"].toArray();
    for (const QJsonValue &item : items) {
      const QString section = item.toObject()["section"].toString();
      QJsonValue value = m_configuration.isEmpty()
                             ? QJsonValue(QJsonValue::Null)
                             : QJsonValue(m_configuration);
      if (m_configuration.contains(section)) {
        value = m_configuration.value(section);
      } else if (!section.isEmpty()) {
        for (const QString &part : section.split('.')) {
          value = value.toObject().value(part);
        }
      }
      results.append(value.isUndefined() ? QJsonValue(QJsonValue::Null)
                                         : value);
    }
    sendResponse(id, results);
  } else if (method == "client/registerCapability" ||
             method == "client/unregisterCapability" ||
             method == "window/workDoneProgress/create" ||
             method == "window/showMessageRequest" ||
             method == "workspace/codeLens/refresh" ||
             method == "workspace/diagnostic/refresh") {
    sendResponse(id, QJsonValue::Null);
  } else if (method == "workspace/semanticTokens/refresh" ||
             method == "workspace/inlayHint/refresh") {
    sendResponse(id, QJsonValue::Null);
    emit refreshRequested();
  } else if (method == "workspace/workspaceFolders") {
    QJsonArray folders;
    if (!m_rootUri.isEmpty()) {
      QJsonObject folder;
      folder["uri"] = m_rootUri;
      folder["name"] = QUrl(m_rootUri).fileName();
      folders.append(folder);
    }
    sendResponse(id, folders);
  } else if (method == "workspace/applyEdit") {
    bool applied = false;
    emit editRequested(parseWorkspaceEdit(params.toObject()["edit"].toObject()),
                       &applied);
    sendResponse(id, QJsonObject{{"applied", applied}});
  } else {
    sendErrorResponse(id, -32601, QString("Method not found: %1").arg(method));
  }
}

void LspClient::handleResponse(int id, const QJsonValue &result,
                               const QJsonValue &errorVal) {
  QString method = m_pendingRequests.take(id);
  if (id == m_pendingCompletionRequestId)
    m_pendingCompletionRequestId = -1;
  if (m_state == State::ShuttingDown) {
    if (method == "shutdown" && m_process) {
      sendNotification("exit", {});
      m_process->closeWriteChannel();
    }
    return;
  }

  if (m_callbacks.contains(id)) {
    const Callback callback = m_callbacks.take(id);
    QString message = errorVal.toObject()["message"].toString();
    const int code = errorVal.toObject()["code"].toInt();
    if (code == -32801 || code == -32802) // ContentModified, ServerCancelled
      message = outdatedError();
    if (callback.context)
      callback.done(result, errorVal.isObject() && message.isEmpty()
                                ? tr("The language server reported an error")
                                : message);
    return;
  }

  if (!errorVal.isNull() && !errorVal.isUndefined()) {
    m_pendingContentUris.remove(id);
    QJsonObject errorObj = errorVal.toObject();
    const QString errorMessage = errorObj["message"].toString();
    LOG_ERROR(QString("LSP error for %1: %2").arg(method).arg(errorMessage));
    if (method == QLatin1String("initialize")) {
      setState(State::Error);
      emit error(errorMessage);
    }
    emit requestFailed(id, method, errorMessage);
    return;
  }

  if (method == "initialize") {
    QJsonObject resultObj = result.toObject();
    QJsonObject caps = resultObj["capabilities"].toObject();
    parseServerCapabilities(caps);
    setState(State::Ready);
    sendNotification("initialized", {});
    if (!m_configuration.isEmpty()) {
      sendNotification("workspace/didChangeConfiguration",
                       QJsonObject{{"settings", m_configuration}});
    }
    emit initialized();
    LOG_INFO("LSP client initialized");
  } else if (method == "workspace/textDocumentContent" ||
             method == "java/classFileContents") {
    const QString uri = m_pendingContentUris.take(id);
    const QString text = result.isString()
                             ? result.toString()
                             : result.toObject()["text"].toString();
    emit documentContentReceived(id, uri, text);
  } else if (method == "textDocument/completion") {
    QList<LspCompletionItem> items;
    QJsonArray itemsArray = result.isArray()
                                ? result.toArray()
                                : result.toObject()["items"].toArray();
    for (const QJsonValue &val : itemsArray) {
      items.append(parseCompletionItem(val.toObject()));
    }
    emit completionReceived(id, items);
  } else if (method == "textDocument/hover") {

    auto flatten = [](const QJsonValue &value) {
      if (value.isString()) {
        return value.toString();
      }
      return value.toObject()["value"].toString();
    };
    QString contents;
    const QJsonValue contentsVal = result.toObject()["contents"];
    if (contentsVal.isArray()) {
      QStringList parts;
      for (const QJsonValue &part : contentsVal.toArray()) {
        const QString text = flatten(part);
        if (!text.trimmed().isEmpty()) {
          parts << text;
        }
      }
      contents = parts.join(QStringLiteral("\n\n"));
    } else {
      contents = flatten(contentsVal);
    }
    emit hoverReceived(id, contents);
  } else if (method == "textDocument/definition") {
    const QList<LspLocation> locations = parseLocations(result);
    emit definitionReceived(id, locations);
  } else if (method == "textDocument/rename") {
    emit renameReceived(id, parseWorkspaceEdit(result.toObject()));
  } else if (method == "textDocument/declaration") {
    const QList<LspLocation> locations = parseLocations(result);
    emit declarationReceived(id, locations);
  } else if (method == "textDocument/typeDefinition") {
    const QList<LspLocation> locations = parseLocations(result);
    emit typeDefinitionReceived(id, locations);
  }
}

void LspClient::handleNotification(const QString &method,
                                   const QJsonObject &params) {
  if (method == "textDocument/publishDiagnostics") {
    QString uri = params["uri"].toString();
    QList<LspDiagnostic> diagnostics;

    QJsonArray diagArray = params["diagnostics"].toArray();
    for (const QJsonValue &val : diagArray) {
      QJsonObject obj = val.toObject();
      LspDiagnostic diag;
      diag.range = LspRange::fromJson(obj["range"].toObject());
      diag.severity =
          static_cast<LspDiagnosticSeverity>(obj["severity"].toInt(1));
      diag.code = obj["code"].toVariant().toString();
      diag.source = obj["source"].toString();
      diag.message = obj["message"].toString();
      diag.raw = obj;
      diagnostics.append(diag);
    }

    const QJsonValue versionVal = params["version"];
    const int version = versionVal.isDouble() ? versionVal.toInt(-1) : -1;
    emit diagnosticsReceived(uri, diagnostics, version);
  } else if (method == "window/showMessage") {
    const QString message = params["message"].toString().trimmed();
    if (params["type"].toInt() <= 2 && !message.isEmpty()) {
      LOG_WARNING(QString("LSP: %1").arg(message));
      emit messageReceived(message);
    }
  }
}

QList<LspLocation> LspClient::parseLocations(const QJsonValue &result) {
  QJsonArray locArray;
  if (result.isArray()) {
    locArray = result.toArray();
  } else if (result.isObject()) {
    locArray.append(result);
  }

  QList<LspLocation> locations;
  for (const QJsonValue &val : locArray) {
    if (!val.isObject()) {
      continue;
    }
    const QJsonObject obj = val.toObject();
    LspLocation loc;
    if (obj.contains("targetUri")) {
      loc.uri = obj["targetUri"].toString();
      const QJsonValue range = obj.contains("targetSelectionRange")
                                   ? obj["targetSelectionRange"]
                                   : obj["targetRange"];
      loc.range = LspRange::fromJson(range.toObject());
    } else {
      loc.uri = obj["uri"].toString();
      loc.range = LspRange::fromJson(obj["range"].toObject());
    }
    if (loc.uri.isEmpty()) {
      continue;
    }
    locations.append(loc);
  }
  return locations;
}

QList<LspTextEdit> LspClient::parseTextEdits(const QJsonValue &value) {
  QList<LspTextEdit> edits;
  for (const QJsonValue &item : value.toArray()) {
    const QJsonObject object = item.toObject();
    edits.append({LspRange::fromJson(object["range"].toObject()),
                  object["newText"].toString()});
  }
  return edits;
}

LspWorkspaceEdit LspClient::parseWorkspaceEdit(const QJsonObject &obj) {
  LspWorkspaceEdit workspaceEdit;
  const QJsonObject changes = obj["changes"].toObject();
  for (const QString &uri : changes.keys())
    workspaceEdit.changes[uri] = parseTextEdits(changes[uri]);

  for (const QJsonValue &value : obj["documentChanges"].toArray()) {
    const QJsonObject change = value.toObject();
    if (change.contains("kind"))
      workspaceEdit.hasFileOperations = true;
    if (change.contains("textDocument") && change.contains("edits")) {
      const QString uri = change["textDocument"].toObject()["uri"].toString();
      workspaceEdit.changes[uri].append(parseTextEdits(change["edits"]));
    }
  }
  return workspaceEdit;
}

static QString markupText(const QJsonValue &value) {
  return value.isString() ? value.toString()
                          : value.toObject()["value"].toString();
}

LspSignatureHelp LspClient::parseSignatureHelp(const QJsonObject &obj) {
  LspSignatureHelp help;
  help.activeSignature = obj["activeSignature"].toInt();
  help.activeParameter = obj["activeParameter"].toInt();
  for (const QJsonValue &value : obj["signatures"].toArray()) {
    const QJsonObject item = value.toObject();
    LspSignatureInfo signature;
    signature.label = item["label"].toString();
    signature.documentation = markupText(item["documentation"]);
    signature.activeParameter =
        item["activeParameter"].toInt(help.activeParameter);
    for (const QJsonValue &parameterValue : item["parameters"].toArray()) {
      const QJsonObject parameter = parameterValue.toObject();
      // The name itself, or where it is in the signature.
      const QJsonArray at = parameter["label"].toArray();
      const int start = at.at(0).toInt();
      signature.parameters.append(
          {at.size() == 2 ? signature.label.mid(start, at.at(1).toInt() - start)
                          : parameter["label"].toString(),
           markupText(parameter["documentation"])});
    }
    help.signatures.append(signature);
  }
  return help;
}

QList<LspCodeAction> LspClient::parseCodeActions(const QJsonValue &value) {
  QList<LspCodeAction> actions;
  for (const QJsonValue &item : value.toArray()) {
    const QJsonObject object = item.toObject();
    if (object.contains("disabled") || object["title"].toString().isEmpty())
      continue;
    LspCodeAction action;
    action.title = object["title"].toString();
    action.kind = object["kind"].toString();
    action.edit = parseWorkspaceEdit(object["edit"].toObject());
    action.isPreferred = object["isPreferred"].toBool();
    // Either an action that may have a command, or a command itself.
    action.command =
        object["command"].isString() ? object : object["command"].toObject();
    action.raw = object;
    actions.append(action);
  }
  return actions;
}

QList<LspInlayHint> LspClient::parseInlayHints(const QJsonValue &value) {
  QList<LspInlayHint> hints;
  for (const QJsonValue &item : value.toArray()) {
    const QJsonObject object = item.toObject();
    LspInlayHint hint;
    hint.position = LspPosition::fromJson(object["position"].toObject());
    hint.kind = object["kind"].toInt();
    if (object["label"].isString()) {
      hint.label = object["label"].toString();
    } else {
      for (const QJsonValue &part : object["label"].toArray())
        hint.label += part.toObject()["value"].toString();
    }
    hints.append(hint);
  }
  return hints;
}

LspCompletionItem LspClient::parseCompletionItem(const QJsonObject &obj) {
  LspCompletionItem item;
  item.label = obj["label"].toString();
  item.kind = obj["kind"].toInt();
  item.detail = obj["detail"].toString();

  const QJsonValue docVal = obj["documentation"];
  if (docVal.isString()) {
    item.documentation = docVal.toString();
  } else if (docVal.isObject()) {
    item.documentation = docVal.toObject()["value"].toString();
  }

  const QJsonObject textEdit = obj["textEdit"].toObject();
  if (textEdit.contains("newText")) {
    item.insertText = textEdit["newText"].toString();
    const QJsonObject range = textEdit.contains("range")
                                  ? textEdit["range"].toObject()
                                  : textEdit["replace"].toObject();
    if (range.contains("start") && range.contains("end"))
      item.textEditRange = LspRange::fromJson(range);
  } else {
    item.insertText = obj["insertText"].toString(item.label);
  }
  item.insertTextFormat = obj["insertTextFormat"].toInt(1);
  item.sortText = obj["sortText"].toString();
  item.filterText = obj["filterText"].toString();
  return item;
}

void LspClient::doInitialize() {
  setState(State::Initializing);

  QJsonObject capabilities;

  QJsonObject textDocumentSync;
  textDocumentSync["openClose"] = true;
  textDocumentSync["save"] = true;

  QJsonObject textDocumentCaps;
  textDocumentCaps["synchronization"] = textDocumentSync;
  textDocumentCaps["completion"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["hover"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["definition"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["declaration"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["typeDefinition"] =
      QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["callHierarchy"] =
      QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["typeHierarchy"] =
      QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["references"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["signatureHelp"] =
      QJsonObject{{"dynamicRegistration", false},
                  {"signatureInformation",
                   QJsonObject{{"activeParameterSupport", true},
                               {"parameterInformation",
                                QJsonObject{{"labelOffsetSupport", true}}}}}};
  textDocumentCaps["documentSymbol"] =
      QJsonObject{{"dynamicRegistration", false},
                  {"hierarchicalDocumentSymbolSupport", true}};
  textDocumentCaps["rename"] =
      QJsonObject{{"dynamicRegistration", false}, {"prepareSupport", false}};
  textDocumentCaps["formatting"] = QJsonObject{{"dynamicRegistration", false}};
  // Without the literal support, servers send commands and no edits.
  textDocumentCaps["codeAction"] = QJsonObject{
      {"dynamicRegistration", false},
      {"isPreferredSupport", true},
      {"dataSupport", true},
      {"resolveSupport", QJsonObject{{"properties", QJsonArray{"edit"}}}},
      {"codeActionLiteralSupport",
       QJsonObject{
           {"codeActionKind",
            QJsonObject{
                {"valueSet",
                 QJsonArray{"", "quickfix", "refactor", "refactor.extract",
                            "refactor.inline", "refactor.rewrite", "source",
                            "source.organizeImports"}}}}}}};
  textDocumentCaps["publishDiagnostics"] =
      QJsonObject{{"versionSupport", true}, {"dataSupport", true}};
  textDocumentCaps["documentHighlight"] =
      QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["inlayHint"] = QJsonObject{{"dynamicRegistration", false}};
  textDocumentCaps["semanticTokens"] = QJsonObject{
      {"dynamicRegistration", false},
      {"requests", QJsonObject{{"full", true}}},
      {"tokenTypes",
       QJsonArray{"namespace", "type",     "class",         "enum",
                  "interface", "struct",   "typeParameter", "parameter",
                  "variable",  "property", "enumMember",    "event",
                  "function",  "method",   "macro",         "keyword",
                  "modifier",  "comment",  "string",        "number",
                  "regexp",    "operator", "decorator"}},
      {"tokenModifiers",
       QJsonArray{"declaration", "definition", "readonly", "static",
                  "deprecated", "abstract", "async", "modification",
                  "documentation", "defaultLibrary"}},
      {"formats", QJsonArray{"relative"}},
      {"overlappingTokenSupport", false},
      {"multilineTokenSupport", false}};

  capabilities["textDocument"] = textDocumentCaps;

  QJsonObject workspaceCaps;
  workspaceCaps["symbol"] = QJsonObject{{"dynamicRegistration", false}};
  workspaceCaps["configuration"] = true;
  workspaceCaps["workspaceFolders"] = true;
  workspaceCaps["textDocumentContent"] =
      QJsonObject{{"dynamicRegistration", false}};
  workspaceCaps["applyEdit"] = true;
  workspaceCaps["workspaceEdit"] = QJsonObject{{"documentChanges", true}};
  workspaceCaps["semanticTokens"] = QJsonObject{{"refreshSupport", true}};
  workspaceCaps["inlayHint"] = QJsonObject{{"refreshSupport", true}};
  capabilities["workspace"] = workspaceCaps;

  QJsonObject params;
  params["processId"] = QJsonValue::Null;
  params["rootUri"] =
      m_rootUri.isEmpty() ? QJsonValue::Null : QJsonValue(m_rootUri);
  params["capabilities"] = capabilities;
  if (!m_rootUri.isEmpty()) {
    params["workspaceFolders"] = QJsonArray{
        QJsonObject{{"uri", m_rootUri}, {"name", QUrl(m_rootUri).fileName()}}};
  }
  if (!m_initializationOptions.isEmpty()) {
    params["initializationOptions"] = m_initializationOptions;
  }

  int id = m_nextRequestId++;
  m_pendingRequests[id] = "initialize";
  sendRequest("initialize", params, id);
}

void LspClient::parseServerCapabilities(const QJsonObject &caps) {
  m_capabilities.documentContentSchemes.clear();
  const auto schemes = caps["workspace"]
                           .toObject()["textDocumentContent"]
                           .toObject()["schemes"]
                           .toArray();
  for (const auto &scheme : schemes) {
    m_capabilities.documentContentSchemes.append(scheme.toString());
  }
  auto isTruthy = [](const QJsonValue &v) {
    return v.isBool() ? v.toBool() : v.isObject();
  };

  m_capabilities.hoverProvider = isTruthy(caps["hoverProvider"]);
  m_capabilities.completionProvider = isTruthy(caps["completionProvider"]);
  m_capabilities.definitionProvider = isTruthy(caps["definitionProvider"]);
  m_capabilities.declarationProvider = isTruthy(caps["declarationProvider"]);
  m_capabilities.typeDefinitionProvider =
      isTruthy(caps["typeDefinitionProvider"]);
  m_capabilities.callHierarchyProvider =
      isTruthy(caps["callHierarchyProvider"]);
  m_capabilities.typeHierarchyProvider =
      isTruthy(caps["typeHierarchyProvider"]);
  m_capabilities.referencesProvider = isTruthy(caps["referencesProvider"]);
  m_capabilities.renameProvider = isTruthy(caps["renameProvider"]);
  m_capabilities.documentSymbolProvider =
      isTruthy(caps["documentSymbolProvider"]);
  m_capabilities.workspaceSymbolProvider =
      isTruthy(caps["workspaceSymbolProvider"]);
  m_capabilities.signatureHelpProvider =
      isTruthy(caps["signatureHelpProvider"]);
  m_capabilities.documentFormattingProvider =
      isTruthy(caps["documentFormattingProvider"]);
  m_capabilities.codeActionProvider = isTruthy(caps["codeActionProvider"]);
  m_capabilities.semanticTokensProvider =
      isTruthy(caps["semanticTokensProvider"].toObject()["full"]);
  const auto strings = [](const QJsonValue &value) {
    QStringList list;
    for (const QJsonValue &item : value.toArray())
      list.append(item.toString());
    return list;
  };
  const QJsonObject legend =
      caps["semanticTokensProvider"].toObject()["legend"].toObject();
  m_capabilities.semanticLegend = {strings(legend["tokenTypes"]),
                                   strings(legend["tokenModifiers"])};
  m_capabilities.documentHighlightProvider =
      isTruthy(caps["documentHighlightProvider"]);
  m_capabilities.inlayHintProvider = isTruthy(caps["inlayHintProvider"]);
  m_capabilities.codeActionResolve =
      caps["codeActionProvider"].toObject()["resolveProvider"].toBool();
  const QJsonObject signature = caps["signatureHelpProvider"].toObject();
  m_capabilities.signatureTriggers =
      strings(signature["triggerCharacters"]).join(QString()) +
      strings(signature["retriggerCharacters"]).join(QString());

  QJsonValue syncVal = caps["textDocumentSync"];
  if (syncVal.isDouble()) {
    m_capabilities.textDocumentSyncKind = syncVal.toInt(1);
  } else if (syncVal.isObject()) {
    m_capabilities.textDocumentSyncKind = syncVal.toObject()["change"].toInt(1);
  }

  LOG_INFO(QString("Server capabilities: hover=%1 completion=%2 definition=%3 "
                   "declaration=%4 typeDefinition=%5 references=%6 rename=%7 "
                   "formatting=%8 codeAction=%9")
               .arg(m_capabilities.hoverProvider)
               .arg(m_capabilities.completionProvider)
               .arg(m_capabilities.definitionProvider)
               .arg(m_capabilities.declarationProvider)
               .arg(m_capabilities.typeDefinitionProvider)
               .arg(m_capabilities.referencesProvider)
               .arg(m_capabilities.renameProvider)
               .arg(m_capabilities.documentFormattingProvider)
               .arg(m_capabilities.codeActionProvider));
}

void LspClient::setState(State state) {
  if (m_state != state) {
    m_state = state;
    emit stateChanged(state);
  }
}
