#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QUrl>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

namespace {

QString g_logPath;
int g_initDelayMs = 0;
bool g_traceContext = false;
QString g_definitionUri;
QString g_hoverText;
QString g_declarationUri;
QString g_typeDefinitionUri;
bool g_declarationEnabled = false;
QString g_documentContent;
QString g_contentScheme;
// Also answers the requests of a full server and takes incremental changes.
bool g_full = false;
// Like a server that is still loading, the first inlay hints are refused.
bool g_loaded = false;
QHash<QString, QString> g_texts;

int offsetOf(const QString &text, const QJsonObject &position) {
  int offset = 0;
  for (int line = position["line"].toInt(); line > 0; --line)
    offset = int(text.indexOf('\n', offset)) + 1;
  return offset + position["character"].toInt();
}

QJsonObject rangeOf(int line, int start, int end) {
  return {{"start", QJsonObject{{"line", line}, {"character", start}}},
          {"end", QJsonObject{{"line", line}, {"character", end}}}};
}

void logLine(const QString &line) {
  if (g_logPath.isEmpty()) {
    return;
  }
  QFile file(g_logPath);
  if (file.open(QIODevice::Append | QIODevice::Text)) {
    file.write(line.toUtf8() + "\n");
  }
}

void writeMessage(const QJsonObject &message, bool flush = true) {
  const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
  const std::string header =
      "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
  std::fwrite(header.data(), 1, header.size(), stdout);
  std::fwrite(body.constData(), 1, body.size(), stdout);
  if (flush) {
    std::fflush(stdout);
  }
}

bool readMessage(QJsonObject &out) {
  int contentLength = -1;
  while (true) {
    std::string line;
    int c = 0;
    while ((c = std::fgetc(stdin)) != EOF && c != '\n') {
      line.push_back(static_cast<char>(c));
    }
    if (c == EOF) {
      return false;
    }
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      break;
    }
    if (line.rfind("Content-Length:", 0) == 0) {
      contentLength = std::atoi(line.substr(15).c_str());
    }
  }
  if (contentLength < 0) {
    return false;
  }
  QByteArray body(contentLength, '\0');
  if (std::fread(body.data(), 1, contentLength, stdin) !=
      static_cast<size_t>(contentLength)) {
    return false;
  }
  out = QJsonDocument::fromJson(body).object();
  return true;
}

void respond(const QJsonValue &id, const QJsonValue &result) {
  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["id"] = id;
  message["result"] = result;
  writeMessage(message);
}

void publishDiagnostics(const QString &uri, const QString &text,
                        const QJsonValue &version, bool flush = true) {
  QJsonObject diagnostic;
  diagnostic["range"] =
      QJsonObject{{"start", QJsonObject{{"line", 0}, {"character", 0}}},
                  {"end", QJsonObject{{"line", 0}, {"character", 1}}}};
  diagnostic["severity"] = 1;
  diagnostic["message"] = text;

  QJsonObject params;
  params["uri"] = QUrl(uri).toString(QUrl::FullyEncoded);
  params["diagnostics"] = QJsonArray{diagnostic};
  if (!version.isUndefined()) {
    params["version"] = version;
  }

  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["method"] = "textDocument/publishDiagnostics";
  message["params"] = params;
  writeMessage(message, flush);
}

void sendServerRequest(const QJsonValue &id, const QString &method,
                       const QJsonObject &params) {
  QJsonObject message;
  message["jsonrpc"] = "2.0";
  message["id"] = id;
  message["method"] = method;
  message["params"] = params;
  writeMessage(message);
}

QJsonObject locationFor(const QString &uri, int line) {
  return QJsonObject{
      {"uri", uri},
      {"range",
       QJsonObject{{"start", QJsonObject{{"line", line}, {"character", 2}}},
                   {"end", QJsonObject{{"line", line}, {"character", 3}}}}}};
}

void handleDocument(const QString &method, const QString &uri, int version,
                    const QString &text) {
  logLine(QString("%1 %2 %3 %4").arg(method, uri).arg(version).arg(text));

  if (method == "textDocument/didChange" && text.contains("CRASH")) {
    std::exit(3);
  }
  if (text.contains("BURST")) {
    for (int i = 0; i < 150; ++i) {
      publishDiagnostics(uri, QString("burst %1").arg(i), version, false);
    }
    std::fflush(stdout);
    return;
  }
  if (text.contains("STALE")) {
    publishDiagnostics(uri, "stale", version - 1);
    publishDiagnostics("file:///marker", "marker", QJsonValue::Undefined);
    return;
  }
  if (text.contains("NOVERSION")) {
    publishDiagnostics(uri, text, QJsonValue::Undefined);
    return;
  }
  publishDiagnostics(uri, text, version);
}

} // namespace

int main(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    const QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg == "--log" && i + 1 < argc) {
      g_logPath = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--init-delay" && i + 1 < argc) {
      g_initDelayMs = QString::fromLocal8Bit(argv[++i]).toInt();
    } else if (arg == "--trace-context") {
      g_traceContext = true;
    } else if (arg == "--definition-uri" && i + 1 < argc) {
      g_definitionUri = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--hover-text" && i + 1 < argc) {
      g_hoverText = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--declaration-uri" && i + 1 < argc) {
      g_declarationEnabled = true;
      g_declarationUri = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--type-definition-uri" && i + 1 < argc) {
      g_typeDefinitionUri = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--document-content" && i + 1 < argc) {
      g_documentContent = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--content-scheme" && i + 1 < argc) {
      g_contentScheme = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--full") {
      g_full = true;
    } else if (arg == "--fail" && i + 1 < argc) {
      std::fprintf(stderr, "%s\n", argv[++i]);
      return 1;
    }
  }

  QJsonObject message;
  while (readMessage(message)) {
    const QString method = message["method"].toString();
    const QJsonValue id = message["id"];
    const QJsonObject params = message["params"].toObject();

    if (method.isEmpty()) {
      const QJsonValue payload =
          message.contains("error") ? message["error"] : message["result"];
      const QString idText =
          id.isString() ? id.toString() : QString::number(id.toInt());
      QString payloadText;
      if (payload.isArray()) {
        payloadText = QString::fromUtf8(
            QJsonDocument(payload.toArray()).toJson(QJsonDocument::Compact));
      } else if (payload.isObject()) {
        payloadText = QString::fromUtf8(
            QJsonDocument(payload.toObject()).toJson(QJsonDocument::Compact));
      } else if (payload.isNull()) {
        payloadText = "null";
      } else {
        payloadText = "undefined";
      }
      logLine(QString("response %1 %2").arg(idText, payloadText));
      continue;
    }

    if (method == "initialize") {
      logLine("initialize");
      logLine("rootUri " + params["rootUri"].toString());
      if (g_traceContext) {
        logLine("cwd " + QDir::currentPath());
        logLine("environment " + qEnvironmentVariable("LIGHTPAD_LSP_TEST_ENV"));
        logLine("initializationOptions " +
                QString::fromUtf8(
                    QJsonDocument(params["initializationOptions"].toObject())
                        .toJson(QJsonDocument::Compact)));
        sendServerRequest(
            "cfg-sections", "workspace/configuration",
            QJsonObject{
                {"items",
                 QJsonArray{
                     QJsonObject{{"section", "pylsp.plugins.jedi.environment"}},
                     QJsonObject{{"section", "python.pythonPath"}},
                     QJsonObject{{"section", "example"}}}}});
      }
      if (g_initDelayMs > 0) {
        QThread::msleep(static_cast<unsigned long>(g_initDelayMs));
      }
      sendServerRequest(
          "cfg", "workspace/configuration",
          QJsonObject{{"items", QJsonArray{QJsonObject{}, QJsonObject{}}}});
      sendServerRequest(77, "client/registerCapability",
                        QJsonObject{{"registrations", QJsonArray{}}});
      sendServerRequest(78, "custom/unknownRequest", QJsonObject{});
      QJsonObject capabilities;
      capabilities["textDocumentSync"] = 1;
      capabilities["definitionProvider"] = true;
      capabilities["completionProvider"] = QJsonObject{};
      capabilities["hoverProvider"] = true;
      capabilities["declarationProvider"] = g_declarationEnabled;
      capabilities["typeDefinitionProvider"] = !g_typeDefinitionUri.isEmpty();
      if (!g_contentScheme.isEmpty()) {
        capabilities["workspace"] = QJsonObject{
            {"textDocumentContent",
             QJsonObject{{"schemes", QJsonArray{g_contentScheme}}}}};
      }
      if (g_full) {
        for (int type : {1, 3})
          writeMessage(
              {{"jsonrpc", "2.0"},
               {"method", "window/showMessage"},
               {"params", QJsonObject{{"type", type},
                                      {"message", QString("m%1").arg(type)}}}});
        capabilities["textDocumentSync"] = 2;
        capabilities["referencesProvider"] = true;
        capabilities["documentHighlightProvider"] = true;
        capabilities["inlayHintProvider"] = true;
        capabilities["codeActionProvider"] =
            QJsonObject{{"resolveProvider", true}};
        capabilities["signatureHelpProvider"] =
            QJsonObject{{"triggerCharacters", QJsonArray{"(", ","}}};
        capabilities["semanticTokensProvider"] = QJsonObject{
            {"full", true},
            {"legend",
             QJsonObject{{"tokenTypes", QJsonArray{"property", "variable"}},
                         {"tokenModifiers",
                          QJsonArray{"readonly", "deprecated", "static"}}}}};
      }
      respond(id, QJsonObject{{"capabilities", capabilities}});
    } else if (method == "workspace/didChangeConfiguration") {
      if (g_traceContext) {
        logLine("settings " +
                QString::fromUtf8(QJsonDocument(params["settings"].toObject())
                                      .toJson(QJsonDocument::Compact)));
      }
    } else if (method == "shutdown") {
      logLine(method);
      respond(id, QJsonValue::Null);
    } else if (method == "exit") {
      logLine(method);
      return 0;
    } else if (method == "textDocument/completion") {
      respond(id, QJsonArray{QJsonObject{{"label", "from-server"}}});
    } else if (method == "textDocument/didOpen") {
      const QJsonObject doc = params["textDocument"].toObject();
      logLine("languageId " + doc["languageId"].toString());
      g_texts[doc["uri"].toString()] = doc["text"].toString();
      handleDocument(method, doc["uri"].toString(), doc["version"].toInt(),
                     doc["text"].toString());
    } else if (method == "textDocument/didChange") {
      const QJsonObject doc = params["textDocument"].toObject();
      const QJsonArray changes = params["contentChanges"].toArray();
      QString text = changes.isEmpty()
                         ? QString()
                         : changes.last().toObject()["text"].toString();
      if (g_full) {
        QString &known = g_texts[doc["uri"].toString()];
        for (const QJsonValue &value : changes) {
          const QJsonObject change = value.toObject();
          const QJsonObject range = change["range"].toObject();
          if (range.isEmpty()) {
            known = change["text"].toString();
            continue;
          }
          const int start = offsetOf(known, range["start"].toObject());
          const int end = offsetOf(known, range["end"].toObject());
          known.replace(start, end - start, change["text"].toString());
          logLine("incremental");
        }
        text = known;
      }
      handleDocument(method, doc["uri"].toString(), doc["version"].toInt(),
                     text);
    } else if (method == "textDocument/didClose" ||
               method == "textDocument/didSave") {
      logLine(QString("%1 %2").arg(
          method, params["textDocument"].toObject()["uri"].toString()));
    } else if (method == "textDocument/definition") {
      const QString uri = params["textDocument"].toObject()["uri"].toString();
      const int line = params["position"].toObject()["line"].toInt();
      logLine(QString("%1 %2 %3").arg(method, uri).arg(line));
      if (!g_definitionUri.isEmpty()) {
        respond(id, locationFor(g_definitionUri, 4));
      } else if (line == 0) {
        respond(id, QJsonValue::Null);
      } else if (line == 1) {
        respond(id, locationFor(uri, line + 10));
      } else if (line == 2) {
        QJsonObject error;
        error["code"] = -32603;
        error["message"] = "definition failed";
        QJsonObject reply;
        reply["jsonrpc"] = "2.0";
        reply["id"] = id;
        reply["error"] = error;
        writeMessage(reply);
      } else {
        respond(id, QJsonArray{locationFor(uri, line + 10)});
      }
    } else if (method == "workspace/textDocumentContent") {
      respond(id, QJsonObject{{"text", g_documentContent}});
    } else if (method == "java/classFileContents") {
      respond(id, g_documentContent);
    } else if (method == "textDocument/declaration" ||
               method == "textDocument/typeDefinition") {
      const QString uri = method == "textDocument/declaration"
                              ? g_declarationUri
                              : g_typeDefinitionUri;
      respond(id, uri.isEmpty() ? QJsonValue(QJsonValue::Null)
                                : QJsonValue(locationFor(uri, 4)));
    } else if (method == "textDocument/hover") {
      logLine(method);
      if (!g_hoverText.isEmpty()) {
        respond(id,
                QJsonObject{{"contents", QJsonObject{{"kind", "markdown"},
                                                     {"value", g_hoverText}}}});
      }
    } else if (g_full && method == "textDocument/semanticTokens/full") {
      // On the first line: a property, and a static constant after it.
      respond(id, QJsonObject{{"data", QJsonArray{0, 5, 5, 0, 0, 0, 7, 5, 1, 5,
                                                  1, 0, 5, 9, 0}}});
    } else if (g_full && method == "textDocument/documentHighlight") {
      respond(id, QJsonArray{QJsonObject{{"range", rangeOf(0, 5, 10)}},
                             QJsonObject{{"range", rangeOf(1, 0, 5)}}});
    } else if (g_full && method == "textDocument/inlayHint" &&
               !std::exchange(g_loaded, true)) {
      writeMessage(
          {{"jsonrpc", "2.0"},
           {"id", id},
           {"error", QJsonObject{{"code", -32801}, {"message", "changed"}}}});
    } else if (g_full && method == "textDocument/inlayHint") {
      respond(id,
              QJsonArray{
                  QJsonObject{
                      {"position", QJsonObject{{"line", 1}, {"character", 5}}},
                      {"kind", 1},
                      {"label", QJsonArray{QJsonObject{{"value", ": "}},
                                           QJsonObject{{"value", "int"}}}}},
                  QJsonObject{
                      {"position", QJsonObject{{"line", 1}, {"character", 2}}},
                      {"kind", 2},
                      {"label", "name:"}}});
    } else if (g_full && method == "textDocument/signatureHelp") {
      respond(id,
              QJsonObject{
                  {"activeSignature", 0},
                  {"activeParameter", 1},
                  {"signatures",
                   QJsonArray{QJsonObject{
                       {"label", "call(int a, int b) -> int"},
                       {"parameters",
                        QJsonArray{QJsonObject{{"label", QJsonArray{5, 10}}},
                                   QJsonObject{
                                       {"label", QJsonArray{12, 17}},
                                       {"documentation", "The second."}}}}}}}});
    } else if (g_full && method == "textDocument/references") {
      const QString uri = params["textDocument"].toObject()["uri"].toString();
      respond(id, QJsonArray{locationFor(uri, 1), locationFor(uri, 0)});
    } else if (g_full && method == "textDocument/codeAction") {
      logLine(
          "codeAction " +
          QString::number(
              params["context"].toObject()["diagnostics"].toArray().size()));
      respond(id, QJsonArray{QJsonObject{{"title", "Rewrite"},
                                         {"kind", "refactor"},
                                         {"data", 1}},
                             QJsonObject{{"title", "Run"},
                                         {"command", "server.run"},
                                         {"arguments", QJsonArray{}}},
                             QJsonObject{{"title", "Fix"},
                                         {"kind", "quickfix"},
                                         {"isPreferred", true},
                                         {"edit", QJsonObject{}}}});
    } else if (g_full && (method == "codeAction/resolve" ||
                          method == "workspace/executeCommand")) {
      const QString uri = g_texts.keys().value(0);
      const QJsonObject edit{
          {"changes",
           QJsonObject{{uri, QJsonArray{QJsonObject{{"range", rangeOf(0, 0, 4)},
                                                    {"newText", "made"}}}}}}};
      if (method == "codeAction/resolve") {
        QJsonObject action = params;
        action["edit"] = edit;
        respond(id, action);
      } else {
        sendServerRequest(90, "workspace/applyEdit",
                          QJsonObject{{"edit", edit}});
        respond(id, QJsonValue::Null);
      }
    } else if (!id.isUndefined()) {
      respond(id, QJsonValue::Null);
    }
  }
  return 0;
}
