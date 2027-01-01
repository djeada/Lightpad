#include "aidebugcontext.h"

#include "../dap/watchmanager.h"
#include "airedactor.h"

#include <QTimer>

namespace {

// Debuggee memory is untrusted: one line, printable and short.
QString plain(const QString &text, int limit) {
  QString line = AiRedactor::stripControls(text).simplified();
  if (line.size() > limit)
    line = line.left(limit) +
           QStringLiteral("... (%1 characters)").arg(text.size());
  return line;
}

} // namespace

int AiDebugSnapshot::sensitiveCount() const {
  int count = 0;
  for (const auto &list : {variables, watches}) {
    for (const Variable &variable : list)
      count += variable.sensitive;
  }
  return count;
}

QString AiDebugSnapshot::text(bool current, bool includeSensitive,
                              const AiPathPolicy &policy) const {
  QString out =
      current ? QStringLiteral("State: CURRENT, the program is paused here "
                               "now.\n")
              : QStringLiteral("State: STALE, the program has moved on since "
                               "this was recorded.\n");
  out += QStringLiteral("Recorded: %1\nSession: %2\nStopped because: %3\n")
             .arg(taken.toString(Qt::ISODate), session, reason);
  if (!exception.isEmpty())
    out += QStringLiteral("Exception: %1\n").arg(exception);
  out += QStringLiteral("\nStack of thread %1:\n").arg(threadId);
  for (qsizetype i = 0; i < frames.size(); ++i) {
    const DapStackFrame &frame = frames[i];
    QString where = plain(frame.source.name, 120);
    const auto target =
        policy.resolve(frame.source.path, AiPathPolicy::Access::Read);
    if (target.ok())
      where = target.relative;
    out += QStringLiteral("%1#%2 %3 at %4:%5\n")
               .arg(frame.id == frameId ? QStringLiteral("> ")
                                        : QStringLiteral("  "))
               .arg(i)
               .arg(plain(frame.name, 160), where)
               .arg(frame.line);
  }
  const auto write = [&](const QList<Variable> &list) {
    QString scope;
    for (const Variable &variable : list) {
      if (variable.scope != scope) {
        scope = variable.scope;
        out += QStringLiteral("\n%1:\n").arg(scope);
      }
      out += QStringLiteral("  %1%2 = %3\n")
                 .arg(variable.name,
                      variable.type.isEmpty()
                          ? QString()
                          : QStringLiteral(" (%1)").arg(variable.type),
                      variable.sensitive && !includeSensitive
                          ? QStringLiteral("(withheld: may be sensitive)")
                          : variable.value);
    }
  };
  write(variables);
  write(watches);
  for (const QString &note : omitted)
    out += QStringLiteral("(%1)\n").arg(note);
  return out;
}

AiDebugCollector::AiDebugCollector(QObject *parent) : QObject(parent) {}

void AiDebugCollector::moved(bool stopped) {
  ++m_generation;
  m_stopped = stopped;
  if (m_done)
    finish(tr("The program continued before its state could be read."));
  emit stoppedChanged();
}

void AiDebugCollector::setClient(DapClient *client,
                                 const QString &sessionName) {
  if (client == m_client) {
    m_session = sessionName;
    return;
  }
  if (m_client)
    QObject::disconnect(m_client, nullptr, this, nullptr);
  m_client = client;
  m_session = sessionName;
  m_event = DapStoppedEvent();
  if (client) {
    connect(client, &DapClient::stopped, this,
            [this](const DapStoppedEvent &event) {
              m_event = event;
              moved(true);
            });
    connect(client, &DapClient::continued, this, [this]() { moved(false); });
    connect(client, &DapClient::terminated, this, [this]() { moved(false); });
    connect(client, &DapClient::inspectionInvalidated, this, [this]() {
      // A value was changed by hand: the stop is the same, the state is not.
      ++m_generation;
      if (m_done)
        finish(tr("The program's state changed while it was being read."));
    });
    connect(client, &DapClient::stateChanged, this,
            [this](DapClient::State state) {
              if (m_stopped && state != DapClient::State::Stopped)
                moved(false);
            });
    connect(client, &QObject::destroyed, this, [this]() { moved(false); });
    connect(client, &DapClient::scopesReceived, this,
            [this](int frameId, const QList<DapScope> &scopes) {
              if (!m_done || frameId != m_snapshot.frameId || m_request != -1)
                return;
              for (const DapScope &scope : scopes) {
                if (scope.expensive)
                  m_snapshot.omitted
                      << tr("Scope \"%1\" was not read because it is large.")
                             .arg(scope.name);
                else if (scope.variablesReference > 0)
                  m_scopes << scope;
              }
              requestVariables();
            });
    connect(client, &DapClient::inspectionVariablesReceived, this,
            [this](int request, const QList<DapVariable> &variables) {
              if (!m_done || request != m_request)
                return;
              const DapScope scope = m_scopes.takeFirst();
              int left = MaxVariables - int(m_snapshot.variables.size());
              for (const DapVariable &variable : variables) {
                if (left-- <= 0) {
                  m_snapshot.omitted
                      << tr("More variables exist in \"%1\".").arg(scope.name);
                  break;
                }
                m_snapshot.variables.append(
                    {plain(scope.name, 60), plain(variable.name, 120),
                     plain(variable.type, 120),
                     plain(variable.value, MaxValueLength),
                     AiRedactor::isSensitiveName(variable.name)});
              }
              requestVariables();
            });
    connect(client, &DapClient::inspectionVariablesFailed, this,
            [this](int request, const QString &message) {
              if (!m_done || request != m_request)
                return;
              const DapScope scope = m_scopes.takeFirst();
              m_snapshot.omitted << tr("\"%1\" could not be read: %2")
                                        .arg(scope.name, plain(message, 200));
              requestVariables();
            });
  }
  moved(client && client->state() == DapClient::State::Stopped);
}

void AiDebugCollector::collect(int frameId, Done done) {
  if (m_done)
    finish(tr("Replaced by a newer request."));
  m_snapshot = AiDebugSnapshot();
  m_scopes.clear();
  m_done = std::move(done);
  if (!isStopped()) {
    finish(m_client ? tr("The program is running. Pause it, or wait for a "
                         "breakpoint.")
                    : tr("There is no debug session."));
    return;
  }
  m_snapshot.generation = m_generation;
  m_snapshot.taken = QDateTime::currentDateTime();
  m_snapshot.session = plain(m_session, 100);
  m_snapshot.threadId = m_client->currentThreadId();
  m_snapshot.reason = plain(m_event.rawReason, 60);
  const QString description =
      m_event.description.isEmpty()
          ? m_event.text
          : m_event.description + QLatin1String(": ") + m_event.text;
  if (!description.trimmed().isEmpty() && m_event.rawReason == "exception")
    m_snapshot.exception = plain(description, 1000);
  const auto frames = m_client->cachedStackFrames(m_snapshot.threadId);
  m_snapshot.frames = frames.mid(0, MaxFrames);
  if (frames.size() > MaxFrames)
    m_snapshot.omitted
        << tr("%1 more stack frames.").arg(frames.size() - MaxFrames);
  if (frames.isEmpty()) {
    finish(tr("The debugger has not reported a stack yet. Try again."));
    return;
  }
  m_snapshot.frameId = frames.first().id;
  for (const DapStackFrame &frame : frames) {
    if (frame.id == frameId)
      m_snapshot.frameId = frameId;
  }
  // Values the user already asked for; they are not evaluated again.
  for (const WatchExpression &watch : WatchManager::instance().allWatches()) {
    if (watch.value.isEmpty() || watch.isError)
      continue;
    m_snapshot.watches.append(
        {QStringLiteral("Watches"), plain(watch.expression, 200),
         plain(watch.type, 120), plain(watch.value, MaxValueLength),
         AiRedactor::isSensitiveName(watch.expression)});
  }
  requestScopes();
}

void AiDebugCollector::requestScopes() {
  m_request = -1; // Waiting for scopes.
  const int generation = m_generation;
  QTimer::singleShot(
      8000, this, [this, generation, taken = m_snapshot.taken]() {
        if (m_done && generation == m_generation && taken == m_snapshot.taken) {
          m_snapshot.omitted << tr("The debugger did not answer in time; "
                                   "variables may be missing.");
          finish();
        }
      });
  m_client->getScopes(m_snapshot.frameId);
}

void AiDebugCollector::requestVariables() {
  if (m_scopes.isEmpty() || m_snapshot.variables.size() >= MaxVariables) {
    finish();
    return;
  }
  m_request = m_client->inspectVariables(m_scopes.first().variablesReference,
                                         {}, 0, MaxVariables);
  if (m_request <= 0)
    finish();
}

void AiDebugCollector::finish(const QString &error) {
  m_request = 0;
  m_scopes.clear();
  Done done = std::move(m_done);
  m_done = nullptr;
  if (done)
    done(m_snapshot, error);
}
