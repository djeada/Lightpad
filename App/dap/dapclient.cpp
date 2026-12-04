#include "dapclient.h"
#include "../core/logging/logger.h"

#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTimer>

namespace {

constexpr int MAX_MESSAGES_PER_PARSE = 100;

constexpr int MAX_DAP_HEADER_BYTES = 8192;

constexpr qint64 MAX_DAP_MESSAGE_BYTES = 2 * 1024 * 1024;

constexpr int DISCARDED_FRAME_SAMPLE_BYTES = 4096;

constexpr int MAX_PENDING_REQUESTS = 2048;

constexpr int INITIALIZE_TIMEOUT_MS = 30000;

constexpr int SERVER_LISTEN_TIMEOUT_MS = 30000;

constexpr const char *CONTENT_LENGTH_HEADER = "Content-Length:";

int findHeaderStart(const QByteArray &buffer, int from = 0) {
  const int canonical = buffer.indexOf(CONTENT_LENGTH_HEADER, from);
  const int lower = buffer.indexOf("content-length:", from);
  if (canonical < 0) {
    return lower;
  }
  if (lower < 0) {
    return canonical;
  }
  return qMin(canonical, lower);
}
} // namespace

DapClient::DapClient(QObject *parent)
    : QObject(parent), m_process(nullptr), m_state(State::Disconnected),
      m_nextSeq(1), m_currentThreadId(0),
      m_functionBreakpointsConfigured(false), m_dataBreakpointsSupported(true),
      m_dataBreakpointsConfigured(false), m_pausePending(false),
      m_isAttach(false) {}

DapClient::~DapClient() { stop(); }

bool DapClient::startSocket(const QString &host, quint16 port) {
  if (m_process || m_socket || m_serverProcess) {
    LOG_WARNING("DAP client already started");
    return false;
  }

  m_serverProgram.clear();
  m_serverArguments.clear();
  return connectSocket(host, port);
}

bool DapClient::connectSocket(const QString &host, quint16 port) {
#ifdef QT_NO_NETWORK
  Q_UNUSED(host);
  Q_UNUSED(port);
  emit error("Socket transport unavailable: Qt built without network support");
  return false;
#else
  m_socket = new QTcpSocket(this);
  m_socketHost = host.isEmpty() ? QStringLiteral("127.0.0.1") : host;
  m_socketPort = port;

  connect(m_socket, &QTcpSocket::readyRead, this, [this]() {
    if (m_socket) {
      handleAdapterData(m_socket->readAll());
    }
  });
  connect(m_socket, &QTcpSocket::disconnected, this,
          &DapClient::onChannelClosed);
  connect(m_socket, &QAbstractSocket::errorOccurred, this,
          [this](QAbstractSocket::SocketError socketError) {
            if (socketError == QAbstractSocket::RemoteHostClosedError) {
              return;
            }
            QString errorMsg = m_socket ? m_socket->errorString()
                                        : QStringLiteral("Unknown error");
            LOG_ERROR(QString("DAP socket error: %1").arg(errorMsg));
            setState(State::Error);
            emit error(
                QString("Failed to connect to debug adapter at %1:%2: %3")
                    .arg(m_socketHost)
                    .arg(m_socketPort)
                    .arg(errorMsg));
          });

  setState(State::Connecting);
  m_socket->connectToHost(m_socketHost, m_socketPort);

  if (!m_socket->waitForConnected(5000)) {
    const QString errorMsg =
        m_socket ? m_socket->errorString() : QStringLiteral("Unknown error");
    LOG_ERROR(QString("Failed to connect to debug adapter at %1:%2: %3")
                  .arg(m_socketHost)
                  .arg(m_socketPort)
                  .arg(errorMsg));
    setState(State::Error);
    emit error(QString("Failed to connect to debug adapter at %1:%2: %3")
                   .arg(m_socketHost)
                   .arg(m_socketPort)
                   .arg(errorMsg));
    if (m_socket) {
      m_socket->disconnect(this);
      m_socket->deleteLater();
      m_socket = nullptr;
    }
    return false;
  }

  LOG_INFO(QString("Connected to debug adapter at %1:%2")
               .arg(m_socketHost)
               .arg(m_socketPort));
  doInitialize();

  return true;
#endif
}

bool DapClient::startServer(const QString &program,
                            const QStringList &arguments) {
  if (m_process || m_socket || m_serverProcess) {
    LOG_WARNING("DAP client already started");
    return false;
  }

  m_serverProgram = program;
  m_serverArguments = arguments;
  m_serverOutput.clear();

  QProcess *server = new QProcess(this);
  m_serverProcess = server;
  server->setProgram(program);
  server->setArguments(arguments);

  connect(server, &QProcess::readyReadStandardOutput, this,
          [this]() { onServerOutput(false); });
  connect(server, &QProcess::readyReadStandardError, this,
          [this]() { onServerOutput(true); });
  connect(server, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
          this, &DapClient::onServerFinished);

  setState(State::Connecting);
  server->start();

  if (!server->waitForStarted(5000)) {
    LOG_ERROR(QString("Failed to start debug adapter: %1").arg(program));
    m_serverProcess = nullptr;
    server->disconnect(this);
    server->deleteLater();
    setState(State::Error);
    emit error("Failed to start debug adapter");
    return false;
  }

  LOG_INFO(QString("Started debug adapter server: %1").arg(program));

  QTimer::singleShot(SERVER_LISTEN_TIMEOUT_MS, this, [this, server]() {
    if (m_serverProcess == server && !m_socket) {
      abortStartup(QString("Debug adapter did not report a listening address "
                           "within %1 seconds")
                       .arg(SERVER_LISTEN_TIMEOUT_MS / 1000));
    }
  });

  return true;
}

void DapClient::onServerOutput(bool isStderr) {
  if (!m_serverProcess) {
    return;
  }

  const QByteArray data = isStderr ? m_serverProcess->readAllStandardError()
                                   : m_serverProcess->readAllStandardOutput();
  if (data.isEmpty()) {
    return;
  }

  DapOutputEvent evt;
  evt.category = isStderr ? QStringLiteral("stderr") : QStringLiteral("stdout");
  evt.output = QString::fromUtf8(data);

  if (m_socket) {
    emit output(evt);
    return;
  }

  m_serverOutput += data;
  if (m_serverOutput.size() > 65536) {
    m_serverOutput = m_serverOutput.right(65536);
  }

  static const QRegularExpression listeningPattern(
      QStringLiteral("listening at:?\\s*\\[?([^\\s\\]]*?)\\]?:(\\d+)"),
      QRegularExpression::CaseInsensitiveOption);
  const QRegularExpressionMatch match =
      listeningPattern.match(QString::fromUtf8(m_serverOutput));
  if (!match.hasMatch()) {
    emit output(evt);
    return;
  }

  QString host = match.captured(1);
  if (host.isEmpty() || host == QLatin1String("::") ||
      host == QLatin1String("0.0.0.0") || host == QLatin1String("localhost")) {
    host = QStringLiteral("127.0.0.1");
  }
  const quint16 port = static_cast<quint16>(match.captured(2).toUInt());
  m_serverOutput.clear();

  if (!connectSocket(host, port)) {
    shutdownServerProcess();
  }
}

void DapClient::onServerFinished(int exitCode,
                                 QProcess::ExitStatus exitStatus) {
  QProcess *finished = qobject_cast<QProcess *>(sender());
  if (!finished || finished != m_serverProcess) {
    return;
  }

  const QString output =
      QString::fromUtf8(m_serverOutput + finished->readAllStandardOutput() +
                        finished->readAllStandardError())
          .trimmed();
  m_serverProcess = nullptr;
  finished->deleteLater();

  if (m_socket || m_stopping) {
    return;
  }

  QString message =
      exitStatus == QProcess::CrashExit
          ? QString("Debug adapter crashed before accepting a connection: %1")
                .arg(m_serverProgram)
          : QString("Debug adapter exited with code %1 before accepting a "
                    "connection: %2")
                .arg(exitCode)
                .arg(m_serverProgram);
  if (!output.isEmpty()) {
    message += QString("\n\n%1").arg(output.left(4000));
  }
  resetSessionState();
  setState(State::Error);
  emit error(message);
  emit terminated();
}

void DapClient::shutdownServerProcess() {
  QProcess *server = m_serverProcess;
  if (!server) {
    return;
  }
  m_serverProcess = nullptr;
  server->disconnect(this);

  if (server->state() != QProcess::NotRunning) {
    server->terminate();
    QTimer::singleShot(2000, server, [server]() {
      if (server->state() != QProcess::NotRunning) {
        server->kill();
      }
      server->deleteLater();
    });
  } else {
    server->deleteLater();
  }
}

void DapClient::abortStartup(const QString &message) {
  LOG_ERROR(QString("DAP: %1").arg(message));
  stop(false);
  setState(State::Error);
  emit error(message);
  emit terminated();
}

void DapClient::resetSessionState() {
  m_buffer.clear();
  m_skipBytes = 0;
  m_skipHead.clear();
  m_skipTail.clear();
  m_pendingRequests.clear();
  m_breakpointArguments.clear();
  m_refusedBreakpoints.clear();
  m_interruptingForBreakpoints = false;
  m_stepping = false;
  m_staleRequests.clear();
  m_interactiveEvaluations.clear();
  m_executingEvaluations.clear();
  m_stackFrames.clear();
  m_stackFrameCounts.clear();
  m_currentThreadId = 0;
  m_capabilities = QJsonObject();
  m_knownThreads.clear();
  m_stoppedThreads.clear();
  m_allThreadsStopped = false;
  m_processId = 0;
  m_processName.clear();
  m_functionBreakpointsConfigured = false;
  m_dataBreakpointsSupported = true;
  m_dataBreakpointsConfigured = false;
  m_pausePending = false;
  m_pauseAllPending = false;
  m_pauseRequested = false;
}

void DapClient::feedAdapterData(const QByteArray &data) {
  handleAdapterData(data);
}

void DapClient::setAdapterMetadata(const QString &adapterId,
                                   const QString &adapterType) {
  m_adapterId = adapterId.trimmed();
  m_adapterType = adapterType.trimmed();
}

bool DapClient::start(const QString &program, const QStringList &arguments) {
  if (m_process) {
    LOG_WARNING("DAP client already started");
    return false;
  }

  m_serverProgram.clear();
  m_serverArguments.clear();
  m_process = new QProcess(this);
  m_process->setProgram(program);
  m_process->setArguments(arguments);

  connect(m_process, &QProcess::readyReadStandardOutput, this,
          &DapClient::onReadyReadStandardOutput);
  connect(m_process, &QProcess::readyReadStandardError, this,
          &DapClient::onReadyReadStandardError);
  connect(m_process, &QProcess::errorOccurred, this,
          &DapClient::onProcessError);
  connect(m_process,
          QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          &DapClient::onProcessFinished);

  setState(State::Connecting);
  m_process->start();

  if (!m_process->waitForStarted(5000)) {
    LOG_ERROR(QString("Failed to start debug adapter: %1").arg(program));
    setState(State::Error);
    emit error("Failed to start debug adapter");
    delete m_process;
    m_process = nullptr;
    return false;
  }

  LOG_INFO(QString("Started debug adapter: %1").arg(program));
  doInitialize();

  return true;
}

void DapClient::stop(bool terminateDebuggee) {
  if (!m_process && !m_socket && !m_serverProcess) {
    return;
  }

  m_stopping = true;
  bool disconnectSent = false;
  if (isDebugging()) {
    QJsonObject args;
    args["terminateDebuggee"] = terminateDebuggee;
    sendRequest("disconnect", args, m_nextSeq++);
    disconnectSent = true;
  }

  if (disconnectSent) {
    if (m_process) {
      m_process->waitForBytesWritten(500);
      m_process->waitForFinished(500);
    }
#ifdef QT_NO_NETWORK
#else
    if (m_socket) {
      m_socket->flush();
      m_socket->waitForBytesWritten(500);
    }
#endif
  }

  shutdownChannel();
  shutdownServerProcess();

  resetSessionState();
  m_stopping = false;
  setState(State::Disconnected);

  LOG_INFO("Debug adapter stopped");
}

bool DapClient::hasLiveChannel() const {
  if (m_process) {
    return m_process->state() != QProcess::NotRunning;
  }
#ifdef QT_NO_NETWORK
  return false;
#else
  if (m_socket) {
    return m_socket->state() == QAbstractSocket::ConnectedState;
  }
  return false;
#endif
}

bool DapClient::writeToAdapter(const QByteArray &bytes) {
  if (m_process) {
    if (m_process->state() == QProcess::NotRunning) {
      return false;
    }
    m_process->write(bytes);
    return true;
  }

#ifdef QT_NO_NETWORK
  return false;
#else
  if (m_socket) {
    if (m_socket->state() != QAbstractSocket::ConnectedState) {
      return false;
    }
    m_socket->write(bytes);
    return true;
  }
  return false;
#endif
}

void DapClient::shutdownChannel() {
  if (QProcess *proc = m_process) {
    m_process = nullptr;
    proc->disconnect(this);

    if (proc->state() != QProcess::NotRunning) {
      proc->terminate();

      QTimer::singleShot(2000, proc, [proc]() {
        if (proc->state() != QProcess::NotRunning) {
          proc->kill();
        }
        proc->deleteLater();
      });
    } else {
      proc->deleteLater();
    }
    return;
  }

#ifdef QT_NO_NETWORK
#else
  if (QTcpSocket *sock = m_socket) {
    m_socket = nullptr;
    m_socketHost.clear();
    m_socketPort = 0;
    sock->disconnect(this);
    sock->flush();
    sock->disconnectFromHost();
    if (sock->state() != QAbstractSocket::UnconnectedState &&
        !sock->waitForDisconnected(1000)) {
      sock->abort();
    }
    sock->deleteLater();
  }
#endif
}

void DapClient::onChannelClosed() {
  QObject *channel = sender();
  const bool isCurrentChannel =
      channel && (channel == m_process || channel == m_socket);
  if (!isCurrentChannel) {
    return;
  }

  const State previousState = m_state;

  LOG_INFO("Debug adapter connection closed");

  shutdownChannel();
  shutdownServerProcess();
  resetSessionState();

  if (m_stopping || previousState == State::Terminated ||
      previousState == State::Disconnected) {
    setState(State::Disconnected);
    return;
  }
  if (previousState == State::Error) {
    emit terminated();
    return;
  }

  setState(State::Terminated);
  emit error("Debug adapter closed the connection before the session ended");
  emit terminated();
}

DapClient::State DapClient::state() const { return m_state; }

bool DapClient::isReady() const {
  return m_state == State::Ready || m_state == State::Running ||
         m_state == State::Stopped;
}

bool DapClient::isDebugging() const {
  return m_state == State::Running || m_state == State::Stopped;
}

void DapClient::launch(const QString &program, const QStringList &args,
                       const QString &cwd, const QMap<QString, QString> &env,
                       bool stopOnEntry) {
  if (!isReady()) {
    LOG_WARNING("DAP: Cannot launch, client not ready");
    return;
  }

  QJsonObject arguments;
  arguments["program"] = program;

  if (!args.isEmpty()) {
    QJsonArray argsArray;
    for (const auto &arg : args) {
      argsArray.append(arg);
    }
    arguments["args"] = argsArray;
  }

  if (!cwd.isEmpty()) {
    arguments["cwd"] = cwd;
  }

  if (!env.isEmpty()) {
    QJsonObject envObj;
    for (auto it = env.begin(); it != env.end(); ++it) {
      envObj[it.key()] = it.value();
    }
    arguments["env"] = envObj;
  }

  arguments["stopOnEntry"] = stopOnEntry;

  arguments["stopAtBeginningOfMainSubprogram"] = stopOnEntry;

  launch(arguments);
}

void DapClient::launch(const QJsonObject &arguments) {
  if (!isReady()) {
    LOG_WARNING("DAP: Cannot launch, client not ready");
    return;
  }

  m_launchConfig = arguments;
  m_isAttach = false;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "launch";
  sendRequest("launch", arguments, seq);
}

void DapClient::attach(int processId) {
  if (!isReady()) {
    LOG_WARNING("DAP: Cannot attach, client not ready");
    return;
  }

  QJsonObject arguments;
  arguments["processId"] = processId;

  attach(arguments);
}

void DapClient::attachRemote(const QString &host, int port) {
  if (!isReady()) {
    LOG_WARNING("DAP: Cannot attach, client not ready");
    return;
  }

  QJsonObject arguments;
  arguments["host"] = host;
  arguments["port"] = port;

  attach(arguments);
}

void DapClient::attach(const QJsonObject &arguments) {
  if (!isReady()) {
    LOG_WARNING("DAP: Cannot attach, client not ready");
    return;
  }

  m_launchConfig = arguments;
  m_isAttach = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "attach";
  sendRequest("attach", arguments, seq);
}

void DapClient::disconnect(bool terminateDebuggee) {
  QJsonObject args;
  args["terminateDebuggee"] = terminateDebuggee;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "disconnect";
  sendRequest("disconnect", args, seq);
}

void DapClient::terminate() {
  if (!supportsTerminateRequest()) {
    LOG_DEBUG("DAP: Adapter does not support terminate; using disconnect "
              "with terminateDebuggee instead");
    disconnect(true);
    return;
  }

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "terminate";
  sendRequest("terminate", {}, seq);
}

void DapClient::configurationDone() {
  if (m_capabilities.contains("supportsConfigurationDoneRequest") &&
      !m_capabilities.value("supportsConfigurationDoneRequest").toBool()) {
    LOG_WARNING("DAP: Skipping configurationDone request (not supported by "
                "adapter)");
    return;
  }

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "configurationDone";
  sendRequest("configurationDone", {}, seq);
  LOG_DEBUG("DAP: Sent configurationDone request");
}

bool DapClient::supportsConfigurationDoneRequest() const {
  return m_capabilities.value("supportsConfigurationDoneRequest").toBool(false);
}

bool DapClient::supportsRestartRequest() const {
  return m_capabilities.value("supportsRestartRequest").toBool(false);
}

bool DapClient::supportsTerminateRequest() const {
  return m_capabilities.value("supportsTerminateRequest").toBool(false);
}

bool DapClient::supportsSetVariable() const {
  return m_capabilities.value("supportsSetVariable").toBool(true);
}

bool DapClient::supportsCompletionsRequest() const {
  return m_capabilities.value("supportsCompletionsRequest").toBool(false);
}

bool DapClient::supportsReadMemoryRequest() const {
  return m_capabilities.value("supportsReadMemoryRequest").toBool(false);
}

bool DapClient::supportsDisassembleRequest() const {
  return m_capabilities.value("supportsDisassembleRequest").toBool(false);
}

bool DapClient::supportsDataBreakpoints() const {
  return m_capabilities.value("supportsDataBreakpoints").toBool(false);
}

bool DapClient::supportsExceptionInfoRequest() const {
  return m_capabilities.value("supportsExceptionInfoRequest").toBool(false);
}

void DapClient::setBreakpoints(const QString &sourcePath,
                               const QList<DapSourceBreakpoint> &breakpoints) {
  QJsonObject source;
  source["path"] = sourcePath;

  QJsonArray bpArray;
  for (const auto &bp : breakpoints) {
    bpArray.append(bp.toJson());
  }

  QJsonObject args;
  args["source"] = source;
  args["breakpoints"] = bpArray;

  sendBreakpointRequest(QString("setBreakpoints:%1").arg(sourcePath), args);
}

void DapClient::setFunctionBreakpoints(const QStringList &functionNames) {

  if (functionNames.isEmpty() && !m_functionBreakpointsConfigured) {
    return;
  }

  QJsonArray bpArray;
  for (const auto &name : functionNames) {
    QJsonObject bp;
    bp["name"] = name;
    bpArray.append(bp);
  }

  QJsonObject args;
  args["breakpoints"] = bpArray;

  sendBreakpointRequest("setFunctionBreakpoints", args);
  m_functionBreakpointsConfigured = !functionNames.isEmpty();
}

void DapClient::setDataBreakpoints(const QList<QJsonObject> &dataBreakpoints) {

  if (dataBreakpoints.isEmpty() && !m_dataBreakpointsConfigured) {
    return;
  }

  if (!m_dataBreakpointsSupported) {
    LOG_DEBUG("DAP: Skipping data breakpoints request (not supported)");
    return;
  }

  QJsonArray bpArray;
  for (const auto &bp : dataBreakpoints) {
    bpArray.append(bp);
  }

  QJsonObject args;
  args["breakpoints"] = bpArray;

  sendBreakpointRequest("setDataBreakpoints", args);
  m_dataBreakpointsConfigured = !dataBreakpoints.isEmpty();
}

void DapClient::setExceptionBreakpoints(const QStringList &filterIds) {
  QJsonArray filters;
  for (const auto &id : filterIds) {
    filters.append(id);
  }

  QJsonObject args;
  args["filters"] = filters;
  sendBreakpointRequest("setExceptionBreakpoints", args);
}

void DapClient::sendBreakpointRequest(const QString &tag,
                                      const QJsonObject &args) {
  // This one supersedes anything refused earlier for the same thing.
  m_refusedBreakpoints.remove(tag);
  const int seq = m_nextSeq++;
  m_pendingRequests[seq] = tag;
  m_breakpointArguments.insert(seq, args);
  sendRequest(tag.section(QLatin1Char(':'), 0, 0), args, seq);
}

void DapClient::interruptToApplyBreakpoints() {
  // A step or a console call ends in a stop by itself, and interrupting either
  // would change what it does; the breakpoints go in at that stop.
  if (m_interruptingForBreakpoints || m_pauseRequested || m_stepping ||
      m_state != State::Running || !m_executingEvaluations.isEmpty() ||
      hasPendingInteractiveEvaluation() || m_knownThreads.isEmpty()) {
    return;
  }
  m_interruptingForBreakpoints = true;
  const int seq = m_nextSeq++;
  m_pendingRequests[seq] = "pause";
  sendRequest("pause",
              QJsonObject{{"threadId", m_currentThreadId > 0
                                           ? m_currentThreadId
                                           : *m_knownThreads.cbegin()}},
              seq);
}

void DapClient::continueExecution(int threadId, bool singleThread) {
  m_stepping = false;
  clearPendingInspectionRequests();

  QJsonObject args;
  args["threadId"] = threadId > 0 ? threadId : m_currentThreadId;
  if (singleThread && supportsSingleThreadExecution())
    args["singleThread"] = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = QString("continue:%1").arg(args["threadId"].toInt());
  sendRequest("continue", args, seq);
}

void DapClient::pause(int threadId) {
  const int resolvedThreadId = threadId > 0 ? threadId : m_currentThreadId;
  if (resolvedThreadId <= 0) {
    m_pausePending = true;
    if (!hasPendingRequestTag("threads")) {
      getThreads();
    } else {
      LOG_DEBUG("DAP: Deferring pause until thread list is available");
    }
    return;
  }

  QJsonObject args;
  args["threadId"] = resolvedThreadId;

  int seq = m_nextSeq++;
  m_pauseRequested = true;
  m_pendingRequests[seq] = "pause";
  sendRequest("pause", args, seq);
}

void DapClient::pauseAllThreads() {
  if (!isDebugging() || allThreadsStopped())
    return;
  m_pauseAllPending = true;
  getThreads();
}

void DapClient::stepOver(int threadId, bool singleThread) {
  m_stepping = true;
  clearPendingInspectionRequests();

  QJsonObject args;
  args["threadId"] = threadId > 0 ? threadId : m_currentThreadId;
  if (singleThread && supportsSingleThreadExecution())
    args["singleThread"] = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "next";
  sendRequest("next", args, seq);
}

void DapClient::stepInto(int threadId, bool singleThread) {
  m_stepping = true;
  clearPendingInspectionRequests();

  QJsonObject args;
  args["threadId"] = threadId > 0 ? threadId : m_currentThreadId;
  if (singleThread && supportsSingleThreadExecution())
    args["singleThread"] = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "stepIn";
  sendRequest("stepIn", args, seq);
}

void DapClient::stepOut(int threadId, bool singleThread) {
  m_stepping = true;
  clearPendingInspectionRequests();

  QJsonObject args;
  args["threadId"] = threadId > 0 ? threadId : m_currentThreadId;
  if (singleThread && supportsSingleThreadExecution())
    args["singleThread"] = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "stepOut";
  sendRequest("stepOut", args, seq);
}

bool DapClient::isThreadStopped(int threadId) const {
  return m_state == State::Stopped && threadId > 0 &&
         (m_allThreadsStopped || m_stoppedThreads.contains(threadId));
}

bool DapClient::selectThread(int threadId) {
  if (!isThreadStopped(threadId))
    return false;
  if (m_currentThreadId != threadId)
    clearPendingInspectionRequests();
  m_currentThreadId = threadId;
  return true;
}

void DapClient::applyContinued(int threadId, bool allThreads) {
  m_pausePending = false;
  m_pauseAllPending = false;
  m_pauseRequested = false;
  // GDB emits continued/stopped around calls made by evaluate. Keep the
  // explicit console request alive until its result arrives. User execution
  // commands retire it before reaching this path.
  m_executingEvaluations.unite(m_interactiveEvaluations);
  clearPendingInspectionRequests(true);
  if (allThreads) {
    m_stoppedThreads.clear();
    m_allThreadsStopped = false;
  } else {
    if (m_allThreadsStopped) {
      m_stoppedThreads = m_knownThreads;
      if (m_currentThreadId > 0)
        m_stoppedThreads.insert(m_currentThreadId);
    }
    m_allThreadsStopped = false;
    m_stoppedThreads.remove(threadId);
    if (m_currentThreadId == threadId && !m_stoppedThreads.isEmpty())
      m_currentThreadId = *m_stoppedThreads.cbegin();
  }
  setState(m_stoppedThreads.isEmpty() ? State::Running : State::Stopped);
  emit continued(threadId, allThreads);
}

void DapClient::respondToStartDebugging(int requestSeq, bool success,
                                        const QString &message) {
  sendResponse(requestSeq, "startDebugging", success, {}, message);
}

void DapClient::restart() {
  // A native restart can reuse the adapter without a continued/terminated
  // event. Retire the previous stop's requests before notifying consumers.
  clearPendingInspectionRequests();
  emit restarting();

  if (supportsRestartRequest()) {
    QJsonObject args;
    args["arguments"] = m_launchConfig;
    int seq = m_nextSeq++;
    m_pendingRequests[seq] = "restart";
    sendRequest("restart", args, seq);
  } else if (!m_serverProgram.isEmpty()) {
    const QString serverProgram = m_serverProgram;
    const QStringList serverArguments = m_serverArguments;

    stop(!m_isAttach);
    if (!startServer(serverProgram, serverArguments)) {
      emit error("Restart failed: could not relaunch debug adapter");
    }
  } else if (m_socket) {
#ifdef QT_NO_NETWORK
    emit error("Restart failed: socket transport unavailable");
#else
    const QString host = m_socketHost;
    const quint16 port = m_socketPort;

    stop(!m_isAttach);
    if (!startSocket(host, port)) {
      emit error("Restart failed: could not reconnect to debug adapter");
    }
#endif
  } else {
    if (!m_process) {
      LOG_WARNING("DAP: Cannot restart, adapter process is not running");
      emit error("Restart failed: debug adapter is not running");
      return;
    }

    const QString adapterProgram = m_process->program();
    const QStringList adapterArguments = m_process->arguments();

    stop(!m_isAttach);
    if (!start(adapterProgram, adapterArguments)) {
      emit error("Restart failed: could not relaunch debug adapter");
    }
  }
}

void DapClient::getThreads() {
  if (hasPendingRequestTag("threads")) {
    return;
  }
  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "threads";
  sendRequest("threads", {}, seq);
}

void DapClient::getStackTrace(int threadId, int startFrame, int levels) {
  const QString pendingTag = QString("stackTrace:%1").arg(threadId);
  if (hasPendingRequestTag(pendingTag)) {
    return;
  }

  QJsonObject args;
  args["threadId"] = threadId;
  if (startFrame > 0)
    args["startFrame"] = startFrame;
  if (levels > 0)
    args["levels"] = levels;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = pendingTag;
  sendRequest("stackTrace", args, seq);
}

void DapClient::getScopes(int frameId) {
  const QString pendingTag = QString("scopes:%1").arg(frameId);
  if (hasPendingRequestTag(pendingTag)) {
    return;
  }

  QJsonObject args;
  args["frameId"] = frameId;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = pendingTag;
  sendRequest("scopes", args, seq);
}

void DapClient::getVariables(int variablesReference, const QString &filter,
                             int start, int count) {
  const QString pendingTag = QString("variables:%1").arg(variablesReference);
  if (hasPendingRequestTag(pendingTag)) {
    return;
  }

  QJsonObject args;
  args["variablesReference"] = variablesReference;
  if (!filter.isEmpty())
    args["filter"] = filter;
  if (start > 0)
    args["start"] = start;
  if (count > 0)
    args["count"] = count;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = pendingTag;
  sendRequest("variables", args, seq);
}

int DapClient::inspectVariables(int variablesReference, const QString &filter,
                                int start, int count) {
  if (!hasLiveChannel() || m_state != State::Stopped ||
      variablesReference <= 0) {
    return 0;
  }
  QJsonObject args{{"variablesReference", variablesReference},
                   {"start", qMax(0, start)}};
  if (count > 0)
    args["count"] = qBound(1, count, 10000);
  if (!filter.isEmpty()) {
    args["filter"] = filter;
  }
  const int seq = m_nextSeq++;
  m_pendingRequests[seq] =
      QString("inspectionVariables:%1").arg(variablesReference);
  sendRequest("variables", args, seq);
  return seq;
}

int DapClient::evaluate(const QString &expression, int frameId,
                        const QString &context, bool interactive) {
  QJsonObject args;
  args["expression"] = expression;
  if (frameId >= 0)
    args["frameId"] = frameId;
  if (!context.isEmpty()) {
    args["context"] = context;
  }

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = QString("evaluate:%1").arg(expression);
  if (interactive)
    m_interactiveEvaluations.insert(seq);
  sendRequest("evaluate", args, seq);
  if (!m_pendingRequests.contains(seq))
    m_interactiveEvaluations.remove(seq);
  return seq;
}

void DapClient::setVariable(int variablesReference, const QString &name,
                            const QString &value) {
  if (!supportsSetVariable()) {
    LOG_WARNING("DAP: setVariable not supported by adapter, ignoring request");
    emit variableSet(name, value, {});
    return;
  }

  QJsonObject args;
  args["variablesReference"] = variablesReference;
  args["name"] = name;
  args["value"] = value;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "setVariable";
  sendRequest("setVariable", args, seq);
}

void DapClient::exceptionInfo(int threadId) {
  if (!supportsExceptionInfoRequest()) {
    LOG_DEBUG("DAP: exceptionInfo not supported by adapter");
    emit exceptionInfoError(threadId,
                            "exceptionInfo is not supported by the adapter");
    return;
  }

  QJsonObject args;
  if (threadId > 0) {
    args["threadId"] = threadId;
  } else if (m_currentThreadId > 0) {
    args["threadId"] = m_currentThreadId;
  }

  int seq = m_nextSeq++;
  m_pendingRequests[seq] =
      QString("exceptionInfo:%1").arg(args.value("threadId").toInt());
  sendRequest("exceptionInfo", args, seq);
}

int DapClient::completions(const QString &text, int column, int frameId) {
  const int seq = m_nextSeq++;
  if (!supportsCompletionsRequest()) {
    QTimer::singleShot(0, this, [this, seq]() {
      emit completionsFailed(seq,
                             "completions is not supported by the adapter");
    });
    return seq;
  }
  QJsonObject args;
  args["text"] = text;
  args["column"] = column;
  if (frameId >= 0)
    args["frameId"] = frameId;
  m_pendingRequests[seq] = "completions";
  sendRequest("completions", args, seq);
  return seq;
}

int DapClient::dataBreakpointInfo(int variablesReference, const QString &name,
                                  int frameId) {
  const int seq = m_nextSeq++;
  if (!supportsDataBreakpoints()) {
    QTimer::singleShot(0, this, [this, seq]() {
      emit dataBreakpointInfoFailed(
          seq, "data breakpoints are not supported by the adapter");
    });
    return seq;
  }
  QJsonObject args;
  if (variablesReference > 0)
    args["variablesReference"] = variablesReference;
  args["name"] = name;
  if (frameId >= 0)
    args["frameId"] = frameId;
  m_pendingRequests[seq] = "dataBreakpointInfo";
  sendRequest("dataBreakpointInfo", args, seq);
  return seq;
}

int DapClient::dataBreakpointInfoForExpression(const QString &expression,
                                               int frameId) {
  return dataBreakpointInfo(0, expression, frameId);
}

int DapClient::readMemory(const QString &memoryReference, int count,
                          int offset) {
  const int seq = m_nextSeq++;
  if (!supportsReadMemoryRequest()) {
    QTimer::singleShot(0, this, [this, seq]() {
      emit memoryFailed(seq, "readMemory is not supported by the adapter");
    });
    return seq;
  }
  QJsonObject args;
  args["memoryReference"] = memoryReference;
  args["count"] = count;
  if (offset != 0)
    args["offset"] = offset;
  m_pendingRequests[seq] = "readMemory";
  sendRequest("readMemory", args, seq);
  return seq;
}

int DapClient::disassemble(const QString &memoryReference, int instructionCount,
                           int instructionOffset, int offset,
                           bool resolveSymbols) {
  const int seq = m_nextSeq++;
  if (!supportsDisassembleRequest()) {
    QTimer::singleShot(0, this, [this, seq]() {
      emit disassemblyFailed(seq,
                             "disassemble is not supported by the adapter");
    });
    return seq;
  }
  QJsonObject args;
  args["memoryReference"] = memoryReference;
  args["instructionCount"] = instructionCount;
  if (instructionOffset != 0)
    args["instructionOffset"] = instructionOffset;
  if (offset != 0)
    args["offset"] = offset;
  args["resolveSymbols"] = resolveSymbols;
  m_pendingRequests[seq] = "disassemble";
  sendRequest("disassemble", args, seq);
  return seq;
}

void DapClient::respondToRunInTerminal(int requestSeq, bool success,
                                       qint64 processId,
                                       const QString &message) {
  LOG_DEBUG(QString("DAP: respondToRunInTerminal — success=%1, pid=%2")
                .arg(success)
                .arg(processId));
  QJsonObject body;
  if (success && processId > 0) {
    body["processId"] = static_cast<int>(processId);
  }

  sendResponse(requestSeq, "runInTerminal", success, body, message);
}

void DapClient::sendRequest(const QString &command,
                            const QJsonObject &arguments, int seq) {
  if (!hasLiveChannel()) {
    LOG_WARNING(QString("DAP: Cannot send %1 request, adapter channel is not "
                        "open")
                    .arg(command));
    m_pendingRequests.remove(seq);
    if (command == "continue" || command == "next" || command == "stepIn" ||
        command == "stepOut" || command == "pause" || command == "restart") {
      QTimer::singleShot(0, this, [this, command]() {
        emit error(
            QString("%1 failed: debug adapter is disconnected").arg(command));
      });
    }
    return;
  }

  if (m_pendingRequests.size() > MAX_PENDING_REQUESTS) {
    int toDrop = m_pendingRequests.size() - MAX_PENDING_REQUESTS;
    auto it = m_pendingRequests.begin();
    while (toDrop > 0 && it != m_pendingRequests.end()) {
      it = m_pendingRequests.erase(it);
      --toDrop;
    }
    LOG_WARNING("DAP: Pruned stale pending requests to prevent memory growth");
  }

  QJsonObject message;
  message["seq"] = seq;
  message["type"] = "request";
  message["command"] = command;
  if (!arguments.isEmpty()) {
    message["arguments"] = arguments;
  }

  QJsonDocument doc(message);
  const QByteArray content = doc.toJson(QJsonDocument::Compact);
  const QByteArray header =
      QString("Content-Length: %1\r\n\r\n").arg(content.size()).toUtf8();

  writeToAdapter(header);
  writeToAdapter(content);

  LOG_DEBUG(QString("DAP request: %1 (seq=%2)").arg(command).arg(seq));

  static const QSet<QString> timedCommands = {"threads",
                                              "stackTrace",
                                              "scopes",
                                              "variables",
                                              "evaluate",
                                              "setVariable",
                                              "exceptionInfo",
                                              "completions",
                                              "readMemory",
                                              "disassemble",
                                              "dataBreakpointInfo",
                                              "continue",
                                              "next",
                                              "stepIn",
                                              "stepOut",
                                              "pause",
                                              "restart"};
  if (m_requestTimeoutMs > 0 && timedCommands.contains(command)) {
    QTimer::singleShot(m_requestTimeoutMs, this, [this, seq, command]() {
      if (!m_pendingRequests.contains(seq)) {
        return;
      }
      LOG_WARNING(
          QString("DAP: %1 request %2 timed out").arg(command).arg(seq));
      emit requestTimedOut(command);
      handleResponse(
          seq, command, false, QJsonValue(),
          QString("Request timed out after %1 ms").arg(m_requestTimeoutMs));
      m_staleRequests.insert(seq);
    });
  }
}

void DapClient::sendResponse(int requestSeq, const QString &command,
                             bool success, const QJsonObject &body,
                             const QString &message) {
  if (!hasLiveChannel()) {
    LOG_WARNING(QString("DAP: Cannot send %1 response, adapter channel is not "
                        "open")
                    .arg(command));
    return;
  }

  QJsonObject response;
  response["seq"] = m_nextSeq++;
  response["type"] = "response";
  response["request_seq"] = requestSeq;
  response["success"] = success;
  response["command"] = command;
  if (!body.isEmpty()) {
    response["body"] = body;
  }
  if (!success && !message.isEmpty()) {
    response["message"] = message;
  }

  QJsonDocument doc(response);
  const QByteArray content = doc.toJson(QJsonDocument::Compact);
  const QByteArray header =
      QString("Content-Length: %1\r\n\r\n").arg(content.size()).toUtf8();

  writeToAdapter(header);
  writeToAdapter(content);
}

void DapClient::onReadyReadStandardOutput() {
  if (!m_process) {
    return;
  }
  handleAdapterData(m_process->readAllStandardOutput());
}

void DapClient::handleAdapterData(const QByteArray &data) {
  m_buffer += data;

  int parsed = 0;
  while (true) {
    if (m_skipBytes > 0) {
      const qint64 available = qMin<qint64>(m_skipBytes, m_buffer.size());
      if (available <= 0) {
        break;
      }
      const QByteArray chunk = m_buffer.left(static_cast<int>(available));
      if (m_skipHead.size() < DISCARDED_FRAME_SAMPLE_BYTES) {
        m_skipHead += chunk.left(DISCARDED_FRAME_SAMPLE_BYTES -
                                 static_cast<int>(m_skipHead.size()));
      }
      m_skipTail = (m_skipTail + chunk.right(DISCARDED_FRAME_SAMPLE_BYTES))
                       .right(DISCARDED_FRAME_SAMPLE_BYTES);
      m_buffer.remove(0, static_cast<int>(available));
      m_skipBytes -= available;
      if (m_skipBytes > 0) {
        break;
      }
      const QByteArray sample = m_skipHead + m_skipTail;
      m_skipHead.clear();
      m_skipTail.clear();
      failDiscardedMessage(sample, QStringLiteral("response too large"));
      continue;
    }

    if (parsed >= MAX_MESSAGES_PER_PARSE) {
      if (!m_parseScheduled) {
        m_parseScheduled = true;
        QTimer::singleShot(0, this, [this]() {
          m_parseScheduled = false;
          handleAdapterData({});
        });
      }
      break;
    }

    const int headerStart = findHeaderStart(m_buffer);
    if (headerStart < 0) {
      const int keep = static_cast<int>(qstrlen(CONTENT_LENGTH_HEADER)) - 1;
      if (m_buffer.size() > keep) {
        const QByteArray garbage = m_buffer.left(m_buffer.size() - keep);
        if (!garbage.trimmed().isEmpty()) {
          LOG_WARNING(QString("DAP: Discarding %1 bytes of non-protocol output")
                          .arg(garbage.size()));
        }
        m_buffer.remove(0, garbage.size());
      }
      break;
    }
    if (headerStart > 0) {
      if (!m_buffer.left(headerStart).trimmed().isEmpty()) {
        LOG_WARNING(QString("DAP: Discarding %1 bytes of non-protocol output")
                        .arg(headerStart));
      }
      m_buffer.remove(0, headerStart);
    }

    const int headerEnd = m_buffer.indexOf("\r\n\r\n");
    if (headerEnd == -1) {
      if (m_buffer.size() > MAX_DAP_HEADER_BYTES) {
        LOG_WARNING("DAP: Header without terminator, resynchronizing");
        m_buffer.remove(0, 1);
        continue;
      }
      break;
    }

    const int nextHeader = findHeaderStart(m_buffer, 1);
    if (nextHeader > 0 && nextHeader < headerEnd) {
      LOG_WARNING("DAP: Discarding truncated header");
      m_buffer.remove(0, nextHeader);
      continue;
    }

    const QByteArray header = m_buffer.left(headerEnd);
    qint64 contentLength = 0;
    bool lengthOk = false;

    const QList<QByteArray> lines = header.split('\n');
    for (QByteArray line : lines) {
      line = line.trimmed();
      if (line.toLower().startsWith("content-length:")) {
        contentLength = line.mid(15).trimmed().toLongLong(&lengthOk);
        break;
      }
    }

    if (!lengthOk || contentLength <= 0) {
      LOG_WARNING("DAP message without Content-Length, skipping header");
      m_buffer.remove(0, headerEnd + 4);
      continue;
    }

    const int messageStart = headerEnd + 4;
    if (contentLength > MAX_DAP_MESSAGE_BYTES) {
      LOG_WARNING(QString("DAP message too large (%1 bytes), discarding frame")
                      .arg(contentLength));
      m_buffer.remove(0, messageStart);
      m_skipBytes = contentLength;
      m_skipHead.clear();
      m_skipTail.clear();
      continue;
    }

    const int messageEnd = messageStart + static_cast<int>(contentLength);
    if (m_buffer.size() < messageEnd) {
      break;
    }

    const QByteArray content =
        m_buffer.mid(messageStart, static_cast<int>(contentLength));
    m_buffer.remove(0, messageEnd);
    ++parsed;

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(content, &parseError);

    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
      LOG_ERROR(QString("Failed to parse DAP message: %1")
                    .arg(parseError.errorString()));
      failDiscardedMessage(content, QStringLiteral("malformed response"));
      continue;
    }

    handleMessage(doc.object());
  }
}

void DapClient::failDiscardedMessage(const QByteArray &sample,
                                     const QString &reason) {
  static const QRegularExpression typePattern(
      QStringLiteral("\"type\"\\s*:\\s*\"response\""));
  static const QRegularExpression seqPattern(
      QStringLiteral("\"request_seq\"\\s*:\\s*(\\d+)"));
  static const QRegularExpression commandPattern(
      QStringLiteral("\"command\"\\s*:\\s*\"([A-Za-z]+)\""));

  const QString text = QString::fromUtf8(sample);
  if (!typePattern.match(text).hasMatch()) {
    return;
  }
  const QRegularExpressionMatch seqMatch = seqPattern.match(text);
  if (!seqMatch.hasMatch()) {
    return;
  }
  const int requestSeq = seqMatch.captured(1).toInt();
  if (m_staleRequests.remove(requestSeq)) {
    return;
  }
  if (!m_pendingRequests.contains(requestSeq)) {
    return;
  }

  QString command = commandPattern.match(text).captured(1);
  if (command.isEmpty()) {
    const QString tag = m_pendingRequests.value(requestSeq);
    command = tag.section(':', 0, 0);
  }
  LOG_WARNING(QString("DAP: Dropping %1 for request %2 (%3)")
                  .arg(reason)
                  .arg(requestSeq)
                  .arg(command));
  handleResponse(requestSeq, command, false, QJsonValue(),
                 QString("Adapter sent a %1").arg(reason));
}

void DapClient::onReadyReadStandardError() {
  if (!m_process) {
    return;
  }

  QString stderrText = QString::fromUtf8(m_process->readAllStandardError());
  LOG_DEBUG(QString("DAP stderr: %1").arg(stderrText.trimmed()));

  DapOutputEvent evt;
  evt.category = "stderr";
  evt.output = stderrText;
  emit output(evt);
}

void DapClient::onProcessError(QProcess::ProcessError processError) {
  Q_UNUSED(processError);
  QString errorMsg = m_process ? m_process->errorString() : "Unknown error";
  LOG_ERROR(QString("DAP process error: %1").arg(errorMsg));
  setState(State::Error);
  emit error(errorMsg);
}

void DapClient::onProcessFinished(int exitCode,
                                  QProcess::ExitStatus exitStatus) {
  QProcess *finishedProcess = qobject_cast<QProcess *>(sender());
  if (!finishedProcess || finishedProcess != m_process) {
    return;
  }

  const State previousState = m_state;
  const QString program = finishedProcess->program();
  const QString stderrText =
      QString::fromUtf8(finishedProcess->readAllStandardError()).trimmed();

  LOG_INFO(QString("Debug adapter exited with code: %1").arg(exitCode));

  m_process = nullptr;
  finishedProcess->deleteLater();
  resetSessionState();

  if (m_stopping || previousState == State::Terminated ||
      previousState == State::Disconnected) {
    setState(State::Disconnected);
    return;
  }

  if (previousState == State::Error) {
    emit terminated();
    return;
  }

  QString message;
  if (exitStatus == QProcess::CrashExit) {
    message = QString("Debug adapter crashed: %1")
                  .arg(program.isEmpty() ? QStringLiteral("unknown adapter")
                                         : program);
  } else if (exitCode != 0) {
    message = QString("Debug adapter exited unexpectedly with code %1: %2")
                  .arg(exitCode)
                  .arg(program.isEmpty() ? QStringLiteral("unknown adapter")
                                         : program);
  } else {
    message = QString("Debug adapter exited before the debug session "
                      "completed: %1")
                  .arg(program.isEmpty() ? QStringLiteral("unknown adapter")
                                         : program);
  }

  if (!stderrText.isEmpty()) {
    message += QString("\n\n%1").arg(stderrText.left(4000));
  }

  setState(exitCode == 0 && exitStatus == QProcess::NormalExit
               ? State::Terminated
               : State::Error);
  emit error(message);
  emit terminated();
}

void DapClient::handleMessage(const QJsonObject &message) {
  QString type = message["type"].toString();

  if (type == "response") {
    int requestSeq = message["request_seq"].toInt();
    QString command = message["command"].toString();
    bool success = message["success"].toBool();
    handleResponse(requestSeq, command, success, message["body"],
                   message["message"].toString());
  } else if (type == "event") {
    QString event = message["event"].toString();
    handleEvent(event, message["body"].toObject());
  } else if (type == "request") {

    int seq = message["seq"].toInt();
    QString command = message["command"].toString();
    handleReverseRequest(seq, command, message["arguments"].toObject());
  }
}

void DapClient::handleResponse(int requestSeq, const QString &command,
                               bool success, const QJsonValue &body,
                               const QString &message) {
  if (m_staleRequests.remove(requestSeq)) {
    LOG_DEBUG(QString("DAP: Dropping stale %1 response (seq=%2)")
                  .arg(command)
                  .arg(requestSeq));
    return;
  }

  QString pendingCommand = m_pendingRequests.take(requestSeq);
  if (success)
    m_breakpointArguments.remove(requestSeq);
  const auto finishEvaluation = qScopeGuard([this, requestSeq]() {
    m_executingEvaluations.remove(requestSeq);
    if (m_interactiveEvaluations.remove(requestSeq))
      emit interactiveEvaluationFinished();
  });

  if (!success) {
    if (command == "configurationDone") {
      LOG_WARNING(QString("DAP: configurationDone failed: %1")
                      .arg(message.isEmpty() ? "Unknown error" : message));
      return;
    }

    // GDB only changes breakpoints while the program is stopped.
    if (message == QLatin1String("notStopped") &&
        m_breakpointArguments.contains(requestSeq)) {
      m_refusedBreakpoints.insert(pendingCommand,
                                  m_breakpointArguments.take(requestSeq));
      interruptToApplyBreakpoints();
      return;
    }
    m_breakpointArguments.remove(requestSeq);

    if (command == "setDataBreakpoints") {
      if (isLikelyUnsupportedRequestMessage(message)) {
        m_dataBreakpointsSupported = false;
        m_dataBreakpointsConfigured = false;
        LOG_WARNING("DAP: Adapter does not support setDataBreakpoints; "
                    "disabling data breakpoint sync");
      } else {
        LOG_WARNING(QString("DAP: setDataBreakpoints failed: %1")
                        .arg(message.isEmpty() ? "Unknown error" : message));
      }
      return;
    }

    if (command == "completions") {
      emit completionsFailed(requestSeq, message);
      return;
    }
    if (command == "dataBreakpointInfo") {
      emit dataBreakpointInfoFailed(requestSeq, message);
      return;
    }
    if (command == "readMemory") {
      emit memoryFailed(requestSeq, message);
      return;
    }
    if (command == "disassemble") {
      emit disassemblyFailed(requestSeq, message);
      return;
    }

    if (command == "variables") {
      if (pendingCommand.startsWith("inspectionVariables:")) {
        emit inspectionVariablesFailed(requestSeq, message);
        return;
      }
      int varRef = 0;
      if (pendingCommand.startsWith("variables:")) {
        varRef = pendingCommand.mid(10).toInt();
      }
      LOG_WARNING(QString("DAP: variables request failed: %1")
                      .arg(message.isEmpty() ? "Unknown error" : message));
      emit variablesReceived(varRef, {});
      emit variablesFailed(varRef, message);
      return;
    }

    if (command == "pause")
      m_pauseRequested = false;
    if (command == "threads" && (m_pausePending || m_pauseAllPending)) {
      m_pausePending = false;
      m_pauseAllPending = false;
      // GDB lists threads only while stopped, but reported them as they
      // started, and its pause interrupts the whole program.
      if (!m_knownThreads.isEmpty()) {
        pause(*m_knownThreads.cbegin());
        return;
      }
      emit error(QString("Pause failed: %1")
                     .arg(message.isEmpty() ? "unable to resolve active thread"
                                            : message));
      return;
    }

    if (command == "launch" || command == "attach") {
      setState(State::Error);
    }
    if (command == "stackTrace") {
      const int threadId = pendingCommand.startsWith("stackTrace:")
                               ? pendingCommand.mid(11).toInt()
                               : m_currentThreadId;
      emit stackTraceFailed(threadId, message);
    }

    LOG_ERROR(QString("DAP error for %1: %2").arg(command).arg(message));

    if (command == "evaluate") {
      if (pendingCommand.isEmpty()) {
        return;
      }
      QString expression = pendingCommand.startsWith("evaluate:")
                               ? pendingCommand.mid(9)
                               : command;
      emit evaluateResponseError(requestSeq, expression, message);
      emit evaluateError(expression, message);
    } else if (command == "exceptionInfo") {
      int threadId = m_currentThreadId;
      if (pendingCommand.startsWith("exceptionInfo:")) {
        threadId = pendingCommand.mid(14).toInt();
      }
      emit exceptionInfoError(threadId,
                              message.isEmpty() ? "Unknown error" : message);
    } else {
      emit error(QString("%1 failed: %2").arg(command).arg(message));
    }
    return;
  }

  QJsonObject bodyObj = body.toObject();

  if (command == "initialize") {
    m_capabilities = bodyObj;
    m_functionBreakpointsConfigured = false;
    if (m_capabilities.contains("supportsDataBreakpoints")) {
      m_dataBreakpointsSupported =
          m_capabilities["supportsDataBreakpoints"].toBool();
    } else {

      m_dataBreakpointsSupported = true;
    }
    m_dataBreakpointsConfigured = false;

    LOG_DEBUG(
        QString("DAP: Capabilities received — "
                "supportsConfigurationDoneRequest=%1, "
                "supportsRestartRequest=%2")
            .arg(m_capabilities.value("supportsConfigurationDoneRequest")
                     .toBool(false))
            .arg(m_capabilities.value("supportsRestartRequest").toBool(false)));

    setState(State::Ready);

    emit initialized();
    LOG_INFO("DAP client initialized");
  } else if (command == "launch") {
    setState(State::Running);
    emit launched();
    LOG_INFO("Debug session launched");
  } else if (command == "attach") {
    setState(State::Running);
    emit attached();
    LOG_INFO("Attached to debug target");
  } else if (command == "disconnect" || command == "terminate") {
    setState(State::Ready);
    emit terminated();
  } else if (command == "setBreakpoints") {
    QString sourcePath;
    if (pendingCommand.startsWith("setBreakpoints:")) {
      sourcePath = pendingCommand.mid(15);
    }

    QList<DapBreakpoint> breakpoints;
    QJsonArray bpArray = bodyObj["breakpoints"].toArray();
    for (const auto &val : bpArray) {
      breakpoints.append(DapBreakpoint::fromJson(val.toObject()));
    }
    int verifiedCount = 0;
    for (const auto &bp : breakpoints) {
      if (bp.verified) {
        ++verifiedCount;
      }
    }
    LOG_DEBUG(QString("DAP: setBreakpoints response for %1 — %2 breakpoints "
                      "(%3 verified)")
                  .arg(sourcePath)
                  .arg(breakpoints.size())
                  .arg(verifiedCount));
    emit breakpointsSet(sourcePath, breakpoints);
  } else if (command == "threads") {
    QList<DapThread> threads;
    m_knownThreads.clear();
    QJsonArray threadArray = bodyObj["threads"].toArray();
    for (const auto &val : threadArray) {
      threads.append(DapThread::fromJson(val.toObject()));
      m_knownThreads.insert(threads.last().id);
    }
    if (m_currentThreadId <= 0 && !threads.isEmpty()) {
      m_currentThreadId = threads.first().id;
    }
    emit threadsReceived(threads);
    if (m_pauseAllPending) {
      m_pauseAllPending = false;
      m_pausePending = false;
      for (const auto &thread : threads) {
        if (!isThreadStopped(thread.id)) {
          pause(thread.id);
          if (!supportsSingleThreadExecution())
            break;
        }
      }
    } else if (m_pausePending) {
      m_pausePending = false;
      if (m_currentThreadId > 0) {
        pause(m_currentThreadId);
      } else {
        emit error("Pause failed: no threads reported by adapter");
      }
    }
  } else if (command == "stackTrace") {
    int threadId = 0;
    if (pendingCommand.startsWith("stackTrace:")) {
      threadId = pendingCommand.mid(11).toInt();
    }

    QList<DapStackFrame> frames;
    QJsonArray frameArray = bodyObj["stackFrames"].toArray();
    for (const auto &val : frameArray) {
      frames.append(DapStackFrame::fromJson(val.toObject()));
    }
    int totalFrames = bodyObj["totalFrames"].toInt(frames.size());
    m_stackFrames.insert(threadId, frames);
    m_stackFrameCounts.insert(threadId, totalFrames);
    emit stackTraceReceived(threadId, frames, totalFrames);
  } else if (command == "scopes") {
    int frameId = 0;
    if (pendingCommand.startsWith("scopes:")) {
      frameId = pendingCommand.mid(7).toInt();
    }

    QList<DapScope> scopes;
    QJsonArray scopeArray = bodyObj["scopes"].toArray();
    for (const auto &val : scopeArray) {
      scopes.append(DapScope::fromJson(val.toObject()));
    }
    emit scopesReceived(frameId, scopes);
  } else if (command == "variables") {
    int varRef = 0;
    if (pendingCommand.startsWith("variables:")) {
      varRef = pendingCommand.mid(10).toInt();
    }

    QList<DapVariable> variables;
    QJsonArray varArray = bodyObj["variables"].toArray();
    for (const auto &val : varArray) {
      variables.append(DapVariable::fromJson(val.toObject()));
    }
    if (pendingCommand.startsWith("inspectionVariables:")) {
      emit inspectionVariablesReceived(requestSeq, variables);
    } else {
      emit variablesReceived(varRef, variables);
    }
  } else if (command == "evaluate") {
    if (pendingCommand.isEmpty()) {
      return;
    }
    QString expression;
    if (pendingCommand.startsWith("evaluate:")) {
      expression = pendingCommand.mid(9);
    }

    QJsonObject valueObject = bodyObj;
    valueObject["value"] = bodyObj["result"];
    emit evaluateValueReceived(requestSeq, DapVariable::fromJson(valueObject));
    emit evaluateResponse(requestSeq, expression, bodyObj["result"].toString(),
                          bodyObj["type"].toString(),
                          bodyObj["variablesReference"].toInt());
    emit evaluateResult(expression, bodyObj["result"].toString(),
                        bodyObj["type"].toString(),
                        bodyObj["variablesReference"].toInt());
  } else if (command == "continue") {
    if (!pendingCommand.startsWith("continue:"))
      return;
    const int requestedThread = pendingCommand.startsWith("continue:")
                                    ? pendingCommand.mid(9).toInt()
                                    : m_currentThreadId;
    applyContinued(bodyObj["threadId"].toInt(requestedThread),
                   bodyObj["allThreadsContinued"].toBool(true));
  } else if (command == "setVariable") {
    emit variableSet(bodyObj["name"].toString(), bodyObj["value"].toString(),
                     bodyObj["type"].toString());
  } else if (command == "setDataBreakpoints") {
    LOG_DEBUG(QString("Data breakpoints set: %1")
                  .arg(bodyObj["breakpoints"].toArray().count()));
  } else if (command == "completions") {
    QList<DapCompletionItem> items;
    for (const auto &val : bodyObj["targets"].toArray()) {
      items.append(DapCompletionItem::fromJson(val.toObject()));
    }
    emit completionsReceived(requestSeq, items);
  } else if (command == "dataBreakpointInfo") {
    emit dataBreakpointInfoReceived(requestSeq,
                                    DapDataBreakpointInfo::fromJson(bodyObj));
  } else if (command == "readMemory") {
    emit memoryReceived(requestSeq, DapMemoryChunk::fromJson(bodyObj));
  } else if (command == "disassemble") {
    QList<DapDisassembledInstruction> items;
    for (const auto &val : bodyObj["instructions"].toArray()) {
      items.append(DapDisassembledInstruction::fromJson(val.toObject()));
    }
    emit disassemblyReceived(requestSeq, items);
  } else if (command == "exceptionInfo") {
    int threadId = m_currentThreadId;
    if (pendingCommand.startsWith("exceptionInfo:")) {
      threadId = pendingCommand.mid(14).toInt();
    }
    const DapExceptionInfo info = DapExceptionInfo::fromJson(bodyObj);
    LOG_DEBUG(QString("DAP: exceptionInfo received — id=%1, breakMode=%2")
                  .arg(info.exceptionId, info.breakMode));
    emit exceptionInfoReceived(threadId, info);
  }
}

void DapClient::handleEvent(const QString &event, const QJsonObject &body) {
  LOG_DEBUG(QString("DAP event: %1").arg(event));

  if (event == "stopped") {
    if (m_stopping || m_state == State::Terminated || m_state == State::Error) {
      return;
    }
    DapStoppedEvent evt = DapStoppedEvent::fromJson(body);
    // Our own interrupt, not asked for by the user or hit by the program.
    const bool onlyForBreakpoints = m_interruptingForBreakpoints &&
                                    !m_pauseRequested &&
                                    evt.reason == DapStoppedReason::Pause;
    m_interruptingForBreakpoints = false;
    m_pauseRequested = false;
    m_stepping = false;
    const auto refused = std::exchange(m_refusedBreakpoints, {});
    for (auto it = refused.constBegin(); it != refused.constEnd(); ++it) {
      sendBreakpointRequest(it.key(), it.value());
    }
    if (onlyForBreakpoints) {
      continueExecution(evt.threadId);
      return;
    }

    for (auto it = m_pendingRequests.begin(); it != m_pendingRequests.end();) {
      if (it.value().startsWith("continue:")) {
        m_staleRequests.insert(it.key());
        it = m_pendingRequests.erase(it);
      } else {
        ++it;
      }
    }
    LOG_DEBUG(QString("DAP: Stopped event — reason=%1, threadId=%2, "
                      "allThreadsStopped=%3")
                  .arg(static_cast<int>(evt.reason))
                  .arg(evt.threadId)
                  .arg(evt.allThreadsStopped));
    if (evt.threadId > 0) {
      m_currentThreadId = evt.threadId;
      m_knownThreads.insert(evt.threadId);
      m_stoppedThreads.insert(evt.threadId);
    }
    m_allThreadsStopped = m_allThreadsStopped || evt.allThreadsStopped;
    setState(State::Stopped);
    emit stopped(evt);
  } else if (event == "continued") {
    if (m_stopping || m_state == State::Terminated || m_state == State::Error) {
      return;
    }
    applyContinued(body["threadId"].toInt(m_currentThreadId),
                   body["allThreadsContinued"].toBool(true));
  } else if (event == "exited") {
    clearPendingInspectionRequests();
    m_currentThreadId = 0;
    emit exited(body["exitCode"].toInt());
    setState(State::Terminated);
  } else if (event == "terminated") {
    clearPendingInspectionRequests();
    m_currentThreadId = 0;
    setState(State::Terminated);
    emit terminated();
  } else if (event == "thread") {
    const int thread = body["threadId"].toInt();
    if (body["reason"] == "exited") {
      m_knownThreads.remove(thread);
      m_stoppedThreads.remove(thread);
      if (m_currentThreadId == thread)
        m_currentThreadId =
            !m_stoppedThreads.isEmpty()
                ? *m_stoppedThreads.cbegin()
                : (m_allThreadsStopped && !m_knownThreads.isEmpty()
                       ? *m_knownThreads.cbegin()
                       : 0);
      if (m_state == State::Stopped && !m_allThreadsStopped &&
          m_stoppedThreads.isEmpty())
        setState(State::Running);
    } else {
      m_knownThreads.insert(thread);
    }
    emit threadEvent(body["threadId"].toInt(), body["reason"].toString());
  } else if (event == "process") {
    m_processId = body["systemProcessId"].toInt();
    m_processName = body["name"].toString();
    emit processChanged(m_processId, m_processName);
  } else if (event == "debugpyAttach") {
    emit childSessionRequested(-1, "attach", body);
  } else if (event == "output") {
    DapOutputEvent evt = DapOutputEvent::fromJson(body);
    emit output(evt);
  } else if (event == "breakpoint") {
    QString reason = body["reason"].toString();
    DapBreakpoint bp = DapBreakpoint::fromJson(body["breakpoint"].toObject());
    emit breakpointChanged(bp, reason);
  } else if (event == "initialized") {

    LOG_DEBUG("DAP: Adapter initialized, ready for configuration");
    emit adapterInitialized();
  }
}

void DapClient::handleReverseRequest(int seq, const QString &command,
                                     const QJsonObject &arguments) {
  LOG_DEBUG(QString("DAP reverse request: %1").arg(command));

  if (command == "startDebugging") {
    if (!isSignalConnected(
            QMetaMethod::fromSignal(&DapClient::childSessionRequested))) {
      respondToStartDebugging(seq, false, "No child session handler available");
      return;
    }
    emit childSessionRequested(seq, arguments["request"].toString("attach"),
                               arguments["configuration"].toObject());
  } else if (command == "runInTerminal") {
    QStringList commandLine;
    const QJsonArray argsArray = arguments["args"].toArray();
    for (const QJsonValue &argValue : argsArray) {
      commandLine.append(argValue.toString());
    }

    LOG_DEBUG(QString("DAP: runInTerminal — command=%1, cwd=%2")
                  .arg(commandLine.join(' '))
                  .arg(arguments["cwd"].toString()));

    if (commandLine.isEmpty()) {
      sendResponse(seq, command, false, {}, "runInTerminal missing command");
      return;
    }

    QMap<QString, QString> env;
    const QJsonObject envObject = arguments["env"].toObject();
    for (auto it = envObject.begin(); it != envObject.end(); ++it) {
      env[it.key()] = it.value().toVariant().toString();
    }

    if (!isSignalConnected(
            QMetaMethod::fromSignal(&DapClient::runInTerminalRequested))) {
      sendResponse(seq, command, false, {}, "No terminal handler available");
      return;
    }

    emit runInTerminalRequested(seq, arguments["kind"].toString("integrated"),
                                arguments["title"].toString(), commandLine,
                                arguments["cwd"].toString(), env);
  } else {

    sendResponse(seq, command, false, {}, "Not supported");
  }
}

void DapClient::doInitialize() {
  setState(State::Initializing);

  QJsonObject args;
  args["clientID"] = "lightpad";
  args["clientName"] = "Lightpad IDE";
  args["adapterID"] = m_adapterId.isEmpty() ? "generic" : m_adapterId;
  args["locale"] = "en-US";
  args["linesStartAt1"] = true;
  args["columnsStartAt1"] = true;
  args["pathFormat"] = "path";

  args["supportsVariableType"] = true;
  args["supportsStartDebuggingRequest"] = isSignalConnected(
      QMetaMethod::fromSignal(&DapClient::childSessionRequested));
  args["supportsVariablePaging"] = true;
  args["supportsRunInTerminalRequest"] = true;
  args["supportsMemoryReferences"] = true;

  int seq = m_nextSeq++;
  m_pendingRequests[seq] = "initialize";
  sendRequest("initialize", args, seq);

  QTimer::singleShot(INITIALIZE_TIMEOUT_MS, this, [this, seq]() {
    if (m_state == State::Initializing &&
        m_pendingRequests.value(seq) == QLatin1String("initialize")) {
      abortStartup(QString("Debug adapter did not respond to initialize "
                           "within %1 seconds")
                       .arg(INITIALIZE_TIMEOUT_MS / 1000));
    }
  });
}

void DapClient::setState(State state) {
  if (m_state != state) {
    m_state = state;
    emit stateChanged(state);
  }
}

bool DapClient::isLikelyUnsupportedRequestMessage(const QString &message) {
  const QString lowered = message.toLower();
  return lowered.contains("not supported") || lowered.contains("unsupported") ||
         lowered.contains("unknown") || lowered.contains("unrecognized") ||
         lowered.contains("not implemented");
}

bool DapClient::hasPendingRequestTag(const QString &tag) const {
  return m_pendingRequests.values().contains(tag);
}

void DapClient::clearPendingInspectionRequests(bool preserveInteractive) {
  m_stackFrames.clear();
  m_stackFrameCounts.clear();
  if (!preserveInteractive) {
    m_interactiveEvaluations.clear();
    m_executingEvaluations.clear();
  }
  emit inspectionInvalidated();
  if (m_staleRequests.size() > MAX_PENDING_REQUESTS) {
    m_staleRequests.clear();
  }
  auto it = m_pendingRequests.begin();
  while (it != m_pendingRequests.end()) {
    const QString &tag = it.value();
    const bool isInspectionRequest =
        tag == "threads" || tag.startsWith("stackTrace:") ||
        tag.startsWith("scopes:") || tag.startsWith("variables:") ||
        tag.startsWith("evaluate:") || tag.startsWith("inspectionVariables:");
    if (isInspectionRequest &&
        !(preserveInteractive && m_interactiveEvaluations.contains(it.key()))) {
      m_staleRequests.insert(it.key());
      it = m_pendingRequests.erase(it);
      continue;
    }
    ++it;
  }
}
