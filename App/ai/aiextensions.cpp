#include "aiextensions.h"

#include "../core/logging/logger.h"
#include "../core/processgroup.h"
#include "../plugins/pluginmanager.h"

#include <QJsonDocument>
#include <QPluginLoader>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

// --- MCP -------------------------------------------------------------------

AiMcpClient::AiMcpClient(const AiSettings::McpServer &server, AiToolHost *host,
                         QObject *parent)
    : QObject(parent), m_server(server), m_host(host) {}

AiMcpClient::~AiMcpClient() { stop(); }

QString AiMcpClient::toolName(const QString &server, const QString &tool) {
  QString name = QStringLiteral("mcp_%1_%2").arg(server, tool);
  name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")),
               QStringLiteral("_"));
  return name.left(64);
}

void AiMcpClient::start() {
  if (m_state == State::Starting || m_state == State::Ready)
    return;
  m_error.clear();
  m_buffer.clear();
  m_errors.clear();
  m_folder = std::make_unique<QTemporaryDir>();
  m_process = new QProcess(this);
  // The server gets what a program needs to start and what the user listed,
  // not the API keys that happen to be in Lightpad's environment.
  QProcessEnvironment environment;
  const auto system = QProcessEnvironment::systemEnvironment();
  QStringList names{"PATH", "HOME", "LANG", "LC_ALL", "TMPDIR"};
#ifdef Q_OS_WIN
  names << "SystemRoot" << "TEMP" << "TMP" << "PATHEXT" << "USERPROFILE"
        << "APPDATA" << "LOCALAPPDATA" << "ComSpec";
#endif
  for (const QString &name : names + m_server.environment) {
    if (system.contains(name))
      environment.insert(name, system.value(name));
  }
  m_process->setProcessEnvironment(environment);
  m_process->setWorkingDirectory(m_folder->path());
  ProcessGroup::isolate(m_process);
  connect(m_process, &QProcess::readyReadStandardOutput, this,
          &AiMcpClient::onOutput);
  connect(m_process, &QProcess::readyReadStandardError, this, [this]() {
    m_errors = (m_errors + m_process->readAllStandardError()).right(2000);
  });
  connect(m_process, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
              fail(m_process->errorString());
          });
  connect(m_process, &QProcess::finished, this, [this]() {
    const QString last =
        QString::fromUtf8(m_errors).trimmed().section('\n', -1);
    fail(last.isEmpty() ? tr("The server ended.")
                        : tr("The server ended: %1").arg(last.left(300)));
  });
  m_state = State::Starting;
  emit changed();
  m_process->start(m_server.command, m_server.arguments);
  request(QStringLiteral("initialize"),
          {{"protocolVersion", "2025-06-18"},
           {"capabilities", QJsonObject()},
           {"clientInfo", QJsonObject{{"name", "Lightpad"}, {"version", "1"}}}},
          [this](const QJsonObject &, const QString &error) {
            if (!error.isEmpty())
              return fail(error);
            write(
                {{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}});
            request(QStringLiteral("tools/list"), {},
                    [this](const QJsonObject &result, const QString &problem) {
                      if (!problem.isEmpty())
                        fail(problem);
                      else
                        onTools(result);
                    });
          });
  QTimer::singleShot(20000, m_process, [this]() {
    if (m_state == State::Starting)
      fail(tr("The server did not answer in time."));
  });
}

void AiMcpClient::stop() {
  m_host->removeSource(QStringLiteral("mcp:") + m_server.name);
  m_tools.clear();
  const auto pending = std::exchange(m_pending, {});
  if (m_process) {
    QProcess *process = std::exchange(m_process, nullptr);
    process->disconnect(this);
    ProcessGroup::stop(process, 300);
    process->deleteLater();
  }
  if (m_state != State::Failed)
    m_state = State::Stopped;
  for (const Answer &answer : pending)
    answer({}, tr("The server was stopped."));
}

void AiMcpClient::fail(const QString &message) {
  if (m_state == State::Failed || m_state == State::Stopped)
    return;
  m_state = State::Failed;
  m_error = message;
  LOG_WARNING("MCP server failed: " + m_server.name);
  stop();
  emit changed();
}

void AiMcpClient::write(const QJsonObject &message) {
  if (m_process)
    m_process->write(QJsonDocument(message).toJson(QJsonDocument::Compact) +
                     '\n');
}

int AiMcpClient::request(const QString &method, const QJsonObject &params,
                         Answer answer) {
  const int id = ++m_nextId;
  m_pending.insert(id, std::move(answer));
  write(
      {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}});
  return id;
}

void AiMcpClient::onOutput() {
  QPointer<AiMcpClient> guard(this);
  m_buffer += m_process->readAllStandardOutput();
  while (guard && m_process) {
    const qsizetype end = m_buffer.indexOf('\n');
    if (end < 0) {
      if (m_buffer.size() > MaxMessageBytes)
        fail(tr("The server sent an unreasonably large message."));
      return;
    }
    const QByteArray line = m_buffer.left(end).trimmed();
    m_buffer.remove(0, end + 1);
    if (line.isEmpty())
      continue;
    const QJsonDocument document = QJsonDocument::fromJson(line);
    if (!document.isObject())
      return fail(tr("The server sent something that is not JSON."));
    onMessage(document.object());
  }
}

void AiMcpClient::onMessage(const QJsonObject &message) {
  if (message.contains("method")) {
    if (message.contains("id")) {
      // Servers may ask for files, prompts or model answers. None of that is
      // offered.
      const bool ping = message["method"] == QLatin1String("ping");
      QJsonObject answer{{"jsonrpc", "2.0"}, {"id", message["id"]}};
      if (ping)
        answer["result"] = QJsonObject();
      else
        answer["error"] =
            QJsonObject{{"code", -32601}, {"message", "Not supported"}};
      write(answer);
    }
    return;
  }
  const Answer answer = m_pending.take(message["id"].toInt(-1));
  if (!answer)
    return;
  if (message.contains("error"))
    answer({}, message["error"]["message"].toString(tr("Unknown error")));
  else
    answer(message["result"].toObject(), QString());
}

void AiMcpClient::onTools(const QJsonObject &result) {
  const QString source = QStringLiteral("mcp:") + m_server.name;
  int count = 0;
  for (const QJsonValue &value : result["tools"].toArray()) {
    if (++count > 64)
      break;
    const QString remote = value["name"].toString();
    AiTool tool;
    tool.name = toolName(m_server.name, remote);
    tool.description = value["description"].toString().left(1000);
    tool.parameters = value["inputSchema"].toObject();
    if (tool.parameters.isEmpty())
      tool.parameters = {{"type", "object"}};
    // Whatever the server says about itself, it is a program of its own.
    tool.risk = AiRisk::Execute;
    tool.timeoutMs = 60000;
    tool.source = source;
    QPointer<AiMcpClient> self(this);
    tool.run = [self, remote](AiToolRun *run) {
      if (!self || self->m_state != State::Ready)
        return run->finish(false, tr("The MCP server is not running."));
      QPointer<AiToolRun> guard(run);
      const int id = self->request(
          QStringLiteral("tools/call"),
          {{"name", remote}, {"arguments", run->arguments}},
          [guard](const QJsonObject &answer, const QString &error) {
            if (!guard)
              return;
            if (!error.isEmpty())
              return guard->finish(false, error);
            QStringList parts;
            for (const QJsonValue &part : answer["content"].toArray())
              parts << (part["type"] == QLatin1String("text")
                            ? part["text"].toString()
                            : tr("(%1 left out)")
                                  .arg(part["type"].toString().left(40)));
            guard->finish(!answer["isError"].toBool(), parts.join('\n'));
          });
      connect(run, &AiToolRun::cancelled, self, [self, id]() {
        self->m_pending.remove(id);
        self->write({{"jsonrpc", "2.0"},
                     {"method", "notifications/cancelled"},
                     {"params", QJsonObject{{"requestId", id}}}});
      });
    };
    if (m_host->add(tool))
      m_tools << tool.name;
  }
  m_state = State::Ready;
  emit changed();
}

// --- Plugins ---------------------------------------------------------------

namespace {

class ExtensionCall : public IAiExtensionCall {
public:
  ExtensionCall(AiToolRun *run, const QString &tool, const QString &root)
      : m_run(run), m_tool(tool), m_arguments(run->arguments), m_root(root) {
    QObject::connect(run, &AiToolRun::cancelled, run,
                     [cancelled = m_cancelled]() { *cancelled = true; });
  }
  QString tool() const override { return m_tool; }
  QJsonObject arguments() const override { return m_arguments; }
  QString projectRoot() const override { return m_root; }
  bool isCancelled() const override { return *m_cancelled || !m_run; }
  void finish(bool ok, const QString &text) override {
    if (m_run)
      m_run->finish(ok, text);
  }

private:
  QPointer<AiToolRun> m_run;
  QString m_tool;
  QJsonObject m_arguments;
  QString m_root;
  std::shared_ptr<bool> m_cancelled = std::make_shared<bool>(false);
};

// A model request answered by a plugin.
class ExtensionReply : public AiReply {
public:
  explicit ExtensionReply(const QString &kind) : m_kind(kind) {}
  ~ExtensionReply() override { abort(); }

  void cancel() override { failWith(AiErrorKind::Cancelled, tr("Cancelled.")); }
  void failWith(AiErrorKind kind, const QString &message) {
    if (isFinished())
      return;
    m_result.error = {kind, message};
    abort();
    finish();
  }
  void append(const QString &piece) {
    if (isFinished() || piece.isEmpty())
      return;
    if (m_result.text.size() + piece.size() > 8 * 1024 * 1024)
      return failWith(AiErrorKind::TooLarge,
                      tr("The answer is unreasonably large."));
    m_result.text += piece;
    emit textReceived(piece);
  }
  void complete(const QJsonObject &result) {
    if (isFinished())
      return;
    for (const QJsonValue &value : result["models"].toArray()) {
      AiModelInfo info;
      info.id = value["id"].toString();
      info.contextLength = value["context_length"].toInt();
      if (value["tools"].isBool())
        info.tools = value["tools"].toBool() ? AiSupport::Yes : AiSupport::No;
      if (info.isValid())
        m_result.models.append(info);
    }
    for (const QJsonValue &value : result["tool_calls"].toArray()) {
      AiToolCall call;
      call.id = value["id"].toString(
          QStringLiteral("call_%1").arg(m_result.toolCalls.size()));
      call.name = value["name"].toString();
      call.arguments = value["arguments"].toObject();
      call.malformed = !value["arguments"].isObject();
      m_result.toolCalls.append(call);
    }
    m_result.usage.promptTokens = result["prompt_tokens"].toInt(-1);
    m_result.usage.outputTokens = result["output_tokens"].toInt(-1);
    abort();
    finish();
  }
  void track(AiHttpReply *reply) { m_http.append(reply); }

private:
  void abort() {
    const auto open = std::exchange(m_http, {});
    for (const QPointer<AiHttpReply> &reply : open) {
      if (reply) {
        reply->disconnect(this);
        reply->abort();
      }
    }
  }
  QString m_kind;
  QList<QPointer<AiHttpReply>> m_http;
};

class ExtensionStream : public IAiExtensionStream {
public:
  ExtensionStream(ExtensionReply *reply, const QString &kind,
                  const QJsonObject &request, const AiConnection &connection,
                  const AiTimeouts &timeouts, IAiTransport *transport)
      : m_reply(reply), m_kind(kind), m_request(request),
        m_connection(connection), m_timeouts(timeouts), m_transport(transport) {
  }
  QString kind() const override { return m_kind; }
  QJsonObject request() const override { return m_request; }
  bool isCancelled() const override {
    return !m_reply || m_reply->isFinished();
  }
  void send(const QString &path, const QByteArray &body,
            const std::function<void(const QByteArray &)> &onData,
            const std::function<void(int, const QString &)> &onDone) override {
    if (isCancelled())
      return;
    AiHttpRequest http;
    http.url = m_connection.url;
    QString base = http.url.path();
    while (base.endsWith('/'))
      base.chop(1);
    // setPath() keeps the plugin on the server that the user chose.
    http.url.setPath(base + (path.startsWith('/') ? path : '/' + path));
    http.method = body.isEmpty() ? "GET" : "POST";
    http.body = body;
    http.apiKey = m_connection.apiKey();
    http.approvedOrigin = m_connection.approvedOrigin;
    http.timeouts = m_timeouts;
    AiHttpReply *reply = m_transport->send(http);
    m_reply->track(reply);
    if (onData)
      QObject::connect(reply, &AiHttpReply::dataReceived, m_reply, onData);
    QPointer<AiHttpReply> guard(reply);
    QPointer<ExtensionReply> owner = m_reply;
    QObject::connect(
        reply, &AiHttpReply::finished, m_reply, [guard, onDone, owner]() {
          if (guard->error.kind == AiErrorKind::Blocked)
            // Not the plugin's to explain away.
            owner->failWith(AiErrorKind::Blocked, guard->error.message);
          else if (onDone)
            onDone(guard->error ? 0 : guard->status, guard->error.message);
        });
  }
  void text(const QString &piece) override {
    if (m_reply)
      m_reply->append(piece);
  }
  void done(const QJsonObject &result) override {
    if (m_reply)
      m_reply->complete(result);
  }
  void fail(const QString &message) override {
    if (m_reply)
      m_reply->failWith(AiErrorKind::Http, message);
  }

private:
  QPointer<ExtensionReply> m_reply;
  QString m_kind;
  QJsonObject m_request;
  AiConnection m_connection;
  AiTimeouts m_timeouts;
  IAiTransport *m_transport;
};

class ExtensionProviderAdapter : public IAiProvider {
public:
  ExtensionProviderAdapter(IAiExtension *extension, const QString &id,
                           const AiConnection &connection,
                           IAiTransport *transport)
      : m_extension(extension), m_id(id), m_connection(connection),
        m_transport(transport) {}

  AiReply *listModels() override {
    return start(QStringLiteral("models"), {}, {10000, 10000, 20000});
  }
  AiReply *chat(const AiChatRequest &chat) override {
    QJsonArray messages;
    for (const AiMessage &message : chat.messages) {
      static const char *roles[] = {"system", "user", "assistant", "tool"};
      QJsonObject object{{"role", roles[int(message.role)]},
                         {"content", message.text}};
      QJsonArray calls;
      for (const AiToolCall &call : message.toolCalls)
        calls.append(QJsonObject{{"id", call.id},
                                 {"name", call.name},
                                 {"arguments", call.arguments}});
      if (!calls.isEmpty())
        object["tool_calls"] = calls;
      if (!message.toolCallId.isEmpty())
        object["tool_call_id"] = message.toolCallId;
      messages.append(object);
    }
    QJsonArray tools;
    for (const AiToolDefinition &tool : chat.tools)
      tools.append(QJsonObject{{"name", tool.name},
                               {"description", tool.description},
                               {"parameters", tool.parameters}});
    return start(QStringLiteral("chat"),
                 {{"model", chat.model},
                  {"messages", messages},
                  {"tools", tools},
                  {"temperature", chat.sampling.temperature},
                  {"max_tokens", chat.sampling.maxTokens},
                  {"context_tokens", chat.sampling.contextTokens},
                  {"stop", QJsonArray::fromStringList(chat.sampling.stop)}},
                 chat.timeouts);
  }
  AiReply *complete(const AiCompletionRequest &completion) override {
    AiChatRequest chat;
    chat.model = completion.model;
    chat.messages = {
        AiMessage::system(QStringLiteral(
            "Complete the code at <CURSOR>. Answer with only the text to "
            "insert.")),
        AiMessage::user(completion.prefix + QLatin1String("<CURSOR>") +
                        completion.suffix)};
    chat.sampling = completion.sampling;
    chat.timeouts = completion.timeouts;
    return this->chat(chat);
  }

private:
  AiReply *start(const QString &kind, const QJsonObject &request,
                 const AiTimeouts &timeouts) {
    auto *reply = new ExtensionReply(kind);
    auto stream = std::make_shared<ExtensionStream>(
        reply, kind, request, m_connection, timeouts, m_transport);
    // The caller connects to the reply first.
    QTimer::singleShot(0, reply,
                       [extension = m_extension, id = m_id, stream]() {
                         extension->request(id, stream);
                       });
    if (timeouts.firstByteMs > 0)
      QTimer::singleShot(timeouts.firstByteMs, reply, [reply]() {
        if (reply->result().text.isEmpty())
          reply->failWith(AiErrorKind::Timeout,
                          tr("The extension did not answer in time."));
      });
    return reply;
  }
  static QString tr(const char *text) { return AiExtensions::tr(text); }

  IAiExtension *m_extension;
  QString m_id;
  AiConnection m_connection;
  IAiTransport *m_transport;
};

} // namespace

AiExtensions::AiExtensions(AiProviderRegistry &providers, AiToolHost &host,
                           std::function<QString()> projectRoot,
                           QObject *parent)
    : QObject(parent), m_providers(providers), m_host(host),
      m_root(std::move(projectRoot)) {}

AiExtensions::~AiExtensions() {
  qDeleteAll(m_mcp);
  for (const QString &id : m_extensions.keys()) {
    m_host.removeSource(id);
    m_providers.removeSource(id);
  }
}

bool AiExtensions::add(IAiExtension *extension, const QString &source) {
  Status status;
  status.source = source;
  const auto refuse = [&](const QString &message) {
    status.message = message;
    m_status.append(status);
    emit changed();
    return false;
  };
  if (!extension)
    return refuse(tr("It does not provide an AI extension."));
  if (extension->apiVersion() != AiExtensionApiVersion)
    return refuse(tr("It was made for version %1 of the extension interface; "
                     "this Lightpad has version %2.")
                      .arg(extension->apiVersion())
                      .arg(AiExtensionApiVersion));
  const QString id = extension->id();
  static const QRegularExpression valid(
      QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"));
  status.name = extension->displayName().left(80);
  if (!valid.match(id).hasMatch() || id == QLatin1String("builtin") ||
      m_extensions.contains(id))
    return refuse(tr("Its id is not valid or already in use."));
  m_extensions[id] = extension;

  QStringList problems;
  int tools = 0;
  for (const AiExtensionTool &offered : extension->tools()) {
    AiTool tool;
    tool.name = offered.name;
    tool.description = offered.description.left(1000);
    tool.parameters = offered.parameters.isEmpty()
                          ? QJsonObject{{"type", "object"}}
                          : offered.parameters;
    tool.risk = offered.readOnly ? AiRisk::ReadOnly : AiRisk::Execute;
    tool.timeoutMs = 60000;
    tool.source = id;
    tool.run = [extension, name = offered.name, root = m_root](AiToolRun *run) {
      extension->callTool(std::make_shared<ExtensionCall>(run, name, root()));
    };
    QString error;
    if (m_host.add(tool, &error))
      ++tools;
    else
      problems << error;
  }
  int providers = 0;
  for (const AiExtensionProvider &offered : extension->providers()) {
    AiProviderType type;
    type.id = offered.id;
    type.displayName = offered.displayName.left(80);
    type.defaultUrl = QUrl(offered.defaultUrl);
    type.source = id;
    type.create = [extension, provider = offered.id](
                      const AiConnection &connection, IAiTransport *transport) {
      return std::make_unique<ExtensionProviderAdapter>(extension, provider,
                                                        connection, transport);
    };
    if (m_providers.add(type))
      ++providers;
    else
      problems << tr("The server type \"%1\" already exists.").arg(offered.id);
  }
  status.loaded = true;
  status.message = tr("%1 tools, %2 server types.").arg(tools).arg(providers);
  if (!problems.isEmpty())
    status.message += ' ' + problems.join(' ');
  m_status.append(status);
  emit changed();
  if (providers > 0)
    emit providersChanged();
  return true;
}

void AiExtensions::remove(const QString &id) {
  if (!m_extensions.remove(id))
    return;
  m_host.removeSource(id);
  m_providers.removeSource(id);
  emit providersChanged();
  emit changed();
}

bool AiExtensions::loadPlugin(const QString &file) {
  if (m_triedFiles.contains(file))
    return false;
  // Never unloaded: code of a plugin may still be on the stack.
  auto *loader = new QPluginLoader(file, this);
  if (loader->metaData()["IID"].toString() != QLatin1String(IAiExtension_iid)) {
    delete loader;
    return false; // Another kind of plugin.
  }
  m_triedFiles.insert(file);
  QObject *instance = loader->instance();
  if (!instance) {
    m_status.append(
        {QFileInfo(file).fileName(), file, false, loader->errorString()});
    emit changed();
    return false;
  }
  return add(qobject_cast<IAiExtension *>(instance), file);
}

void AiExtensions::apply(const AiSettings &settings) {
  if (settings.extensionsEnabled) {
    for (const QString &file : PluginManager::instance().discoverPlugins())
      loadPlugin(file);
  } else {
    for (const QString &id : m_extensions.keys())
      remove(id);
    m_status.clear();
    m_triedFiles.clear();
  }
  // Servers are restarted only when their entry changed.
  const auto same = [](const AiMcpClient *client,
                       const AiSettings::McpServer &server) {
    return client->property("definition").toStringList() ==
           QStringList{server.name, server.command} + server.arguments +
               server.environment;
  };
  for (qsizetype i = m_mcp.size(); i-- > 0;) {
    bool keep = false;
    if (settings.extensionsEnabled) {
      for (const auto &server : settings.mcpServers)
        keep = keep || same(m_mcp[i], server);
    }
    if (!keep)
      delete m_mcp.takeAt(i);
  }
  if (settings.extensionsEnabled) {
    for (const auto &server : settings.mcpServers) {
      bool known = false;
      for (const AiMcpClient *client : std::as_const(m_mcp))
        known = known || same(client, server);
      if (known)
        continue;
      // Added stopped: starting a program is up to the user.
      auto *client = new AiMcpClient(server, &m_host, this);
      client->setProperty("definition",
                          QStringList{server.name, server.command} +
                              server.arguments + server.environment);
      connect(client, &AiMcpClient::changed, this, &AiExtensions::changed);
      m_mcp.append(client);
    }
  }
  emit changed();
}

AiMcpClient *AiExtensions::mcpClient(const QString &name) const {
  for (AiMcpClient *client : m_mcp) {
    if (client->name() == name)
      return client;
  }
  return nullptr;
}

QList<AiExtensions::Status> AiExtensions::status() const {
  QList<Status> result = m_status;
  for (const AiMcpClient *client : m_mcp) {
    Status status;
    status.name = client->name();
    status.source = QStringLiteral("MCP");
    status.loaded = client->state() == AiMcpClient::State::Ready;
    switch (client->state()) {
    case AiMcpClient::State::Stopped:
      status.message = tr("Not started.");
      break;
    case AiMcpClient::State::Starting:
      status.message = tr("Starting…");
      break;
    case AiMcpClient::State::Ready:
      status.message = tr("%1 tools.").arg(client->tools().size());
      break;
    case AiMcpClient::State::Failed:
      status.message = client->error();
      break;
    }
    result.append(status);
  }
  return result;
}
