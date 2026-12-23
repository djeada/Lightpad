#include "aitools.h"

#include "airedactor.h"

#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>

void AiToolRun::finish(bool ok, const QString &text) {
  if (m_done)
    return;
  m_done = true;
  emit finished(ok, text);
}

AiToolHost::AiToolHost(PolicyFactory policy, QObject *parent)
    : QObject(parent), m_policy(std::move(policy)) {}

AiToolHost::~AiToolHost() {
  m_callback = nullptr;
  if (m_run) {
    m_run->m_done = true;
    emit m_run->cancelled();
    delete m_run;
  }
}

bool AiToolHost::add(const AiTool &tool, QString *error) {
  static const QRegularExpression name(
      QStringLiteral("^[A-Za-z][A-Za-z0-9_-]{0,63}$"));
  QString message;
  if (!name.match(tool.name).hasMatch())
    message = tr("\"%1\" is not a valid tool name.").arg(tool.name.left(80));
  else if (find(tool.name))
    message = tr("A tool named \"%1\" already exists.").arg(tool.name);
  else if (!tool.run)
    message = tr("The tool \"%1\" cannot be run.").arg(tool.name);
  if (error)
    *error = message;
  if (!message.isEmpty())
    return false;
  m_tools.append(tool);
  return true;
}

void AiToolHost::removeSource(const QString &source) {
  if (isBusy() && m_tool.source == source)
    cancel();
  m_tools.removeIf(
      [&source](const AiTool &tool) { return tool.source == source; });
}

const AiTool *AiToolHost::find(const QString &name) const {
  for (const AiTool &tool : m_tools) {
    if (tool.name == name)
      return &tool;
  }
  return nullptr;
}

QList<AiToolDefinition> AiToolHost::definitions() const {
  QList<AiToolDefinition> result;
  for (const AiTool &tool : m_tools) {
    if (inScope(tool) && permission(tool) != AiSettings::Permission::Deny)
      result.append({tool.name, tool.description, tool.parameters});
  }
  return result;
}

bool AiToolHost::inScope(const AiTool &tool) const {
  return m_scope == Scope::All ||
         (tool.readsProject && tool.risk == AiRisk::ReadOnly &&
          !tool.sensitive && tool.source == QLatin1String("builtin"));
}

AiSettings::Permission AiToolHost::defaultPermission(const AiTool &tool) {
  return tool.risk == AiRisk::ReadOnly && !tool.sensitive &&
                 tool.source == QLatin1String("builtin")
             ? AiSettings::Permission::Allow
             : AiSettings::Permission::Ask;
}

AiSettings::Permission AiToolHost::permission(const AiTool &tool) const {
  const auto fallback = defaultPermission(tool);
  const auto chosen = m_permissions.value(tool.name, fallback);
  if (chosen == AiSettings::Permission::Allow)
    return fallback;
  return chosen;
}

bool AiToolHost::validate(const QJsonValue &value, const QJsonObject &schema,
                          QString *error, int depth) {
  const auto fail = [error](const QString &message) {
    if (error)
      *error = message;
    return false;
  };
  if (depth > 12)
    return fail(tr("nested too deeply"));
  const QJsonValue type = schema["type"];
  const auto isType = [&value](const QString &name) {
    if (name == QLatin1String("object"))
      return value.isObject();
    if (name == QLatin1String("array"))
      return value.isArray();
    if (name == QLatin1String("string"))
      return value.isString();
    if (name == QLatin1String("boolean"))
      return value.isBool();
    if (name == QLatin1String("number"))
      return value.isDouble();
    if (name == QLatin1String("integer"))
      return value.isDouble() &&
             value.toDouble() == double(qint64(value.toDouble()));
    if (name == QLatin1String("null"))
      return value.isNull();
    return true;
  };
  if (type.isString() && !isType(type.toString()))
    return fail(tr("must be of type %1").arg(type.toString()));
  if (type.isArray()) {
    bool any = false;
    for (const QJsonValue &entry : type.toArray())
      any = any || isType(entry.toString());
    if (!any)
      return fail(tr("has the wrong type"));
  }
  if (schema["enum"].isArray() && !schema["enum"].toArray().contains(value))
    return fail(tr("is not one of the allowed values"));
  if (value.isDouble()) {
    if (schema["minimum"].isDouble() &&
        value.toDouble() < schema["minimum"].toDouble())
      return fail(tr("is too small"));
    if (schema["maximum"].isDouble() &&
        value.toDouble() > schema["maximum"].toDouble())
      return fail(tr("is too large"));
  }
  if (value.isArray()) {
    const QJsonArray array = value.toArray();
    if (array.size() < schema["minItems"].toInt(0))
      return fail(tr("has too few entries"));
    if (array.size() > schema["maxItems"].toInt(10000))
      return fail(tr("has too many entries"));
    if (schema["items"].isObject()) {
      for (qsizetype i = 0; i < array.size(); ++i) {
        QString inner;
        if (!validate(array[i], schema["items"].toObject(), &inner, depth + 1))
          return fail(QStringLiteral("[%1] %2").arg(i).arg(inner));
      }
    }
  }
  if (value.isObject()) {
    const QJsonObject object = value.toObject();
    const QJsonObject properties = schema["properties"].toObject();
    for (const QJsonValue &name : schema["required"].toArray()) {
      if (!object.contains(name.toString()))
        return fail(tr("\"%1\" is missing").arg(name.toString()));
    }
    for (auto it = object.begin(); it != object.end(); ++it) {
      if (properties.contains(it.key())) {
        QString inner;
        if (!validate(*it, properties[it.key()].toObject(), &inner, depth + 1))
          return fail(QStringLiteral("\"%1\" %2").arg(it.key(), inner));
      } else if (schema["additionalProperties"].isBool() &&
                 !schema["additionalProperties"].toBool()) {
        return fail(tr("\"%1\" is not a known argument").arg(it.key()));
      }
    }
  }
  return true;
}

bool AiToolHost::checkPaths(QJsonObject &arguments, const AiTool &tool,
                            QString *error) {
  const AiPathPolicy policy = m_policy();
  const auto access = tool.risk == AiRisk::ReadOnly
                          ? AiPathPolicy::Access::Read
                          : AiPathPolicy::Access::Write;
  // People write "@src/a.cpp" to attach a file, and models copy it. Undone
  // before the policy looks at the path, and only if no such file exists.
  const auto withoutMention = [&policy](const QString &path) {
    const QString plain = path.trimmed().mid(1);
    const QDir root(policy.root());
    return path.trimmed().startsWith('@') && !plain.isEmpty() &&
                   !root.exists(path.trimmed()) && root.exists(plain)
               ? plain
               : path;
  };
  // Anywhere in the arguments, not just at the top.
  std::function<bool(QJsonValue &, const QJsonObject &)> check =
      [&](QJsonValue &value, const QJsonObject &schema) {
        const QString format = schema["format"].toString();
        if (value.isString() && format == QLatin1String("workspace-path")) {
          const auto target =
              policy.resolve(withoutMention(value.toString()), access);
          if (!target.ok()) {
            *error = target.message;
            return false;
          }
          value = target.relative;
        } else if (value.isString() &&
                   format == QLatin1String("workspace-folder")) {
          const auto target =
              policy.resolveFolder(withoutMention(value.toString()));
          if (!target.ok()) {
            *error = target.message;
            return false;
          }
          value = target.relative;
        } else if (value.isObject()) {
          QJsonObject object = value.toObject();
          const QJsonObject properties = schema["properties"].toObject();
          for (auto it = object.begin(); it != object.end(); ++it) {
            QJsonValue child = *it;
            if (!check(child, properties[it.key()].toObject()))
              return false;
            *it = child;
          }
          value = object;
        } else if (value.isArray()) {
          QJsonArray array = value.toArray();
          for (qsizetype i = 0; i < array.size(); ++i) {
            QJsonValue child = array[i];
            if (!check(child, schema["items"].toObject()))
              return false;
            array[i] = child;
          }
          value = array;
        }
        return true;
      };
  QJsonValue value = arguments;
  if (!check(value, tool.parameters))
    return false;
  arguments = value.toObject();
  return true;
}

void AiToolHost::completeLater(AiToolOutcome::Status status,
                               const QString &text, bool malformed) {
  const int generation = m_generation;
  QTimer::singleShot(0, this, [=]() {
    if (generation == m_generation && m_callback)
      complete(status, text, malformed);
  });
}

bool AiToolHost::canApprove(const AiTool &tool) {
  return tool.risk != AiRisk::ReadOnly && !tool.sensitive &&
         tool.source == QLatin1String("builtin");
}

bool AiToolHost::approvesItself() const {
  if (m_approval.elevated || !canApprove(m_tool) ||
      m_permissions.value(m_tool.name, AiSettings::Permission::Allow) ==
          AiSettings::Permission::Ask)
    return false;
  switch (m_autoApprove) {
  case AutoApprove::Nothing:
    return false;
  case AutoApprove::Edits:
    return m_tool.risk == AiRisk::Write && !m_editsRunCode;
  case AutoApprove::EditsAndCommands:
    return true;
  }
  return false;
}

void AiToolHost::invoke(const AiToolCall &call, Callback done) {
  Q_ASSERT(!isBusy());
  ++m_generation;
  m_callback = std::move(done);
  m_waiting = false;
  m_autoApproved = false;
  m_elapsed.start();
  m_tool = AiTool();
  m_tool.name = call.name.left(80);
  m_arguments = call.arguments;
  m_approval = AiApproval();

  const auto malformed = [this](const QString &message) {
    completeLater(AiToolOutcome::Status::Failed, message, true);
  };
  const AiTool *tool = find(call.name);
  if (!tool || permission(*tool) == AiSettings::Permission::Deny) {
    QStringList names;
    for (const AiToolDefinition &definition : definitions())
      names << definition.name;
    if (tool)
      return completeLater(
          AiToolOutcome::Status::Refused,
          tr("The user has turned off the tool \"%1\".").arg(call.name));
    return malformed(tr("There is no tool named \"%1\". Available: %2.")
                         .arg(m_tool.name, names.join(QLatin1String(", "))));
  }
  m_tool = *tool;
  if (!inScope(*tool))
    return malformed(tr("%1 is not available here: in chat you can only read "
                        "the project. Answer the user instead.")
                         .arg(m_tool.name));
  if (call.malformed)
    return malformed(
        tr("The arguments of %1 were not a JSON object.").arg(m_tool.name));
  QString error;
  if (!validate(call.arguments, m_tool.parameters, &error))
    return malformed(
        tr("The arguments of %1 are not valid: %2.").arg(m_tool.name, error));
  if (!checkPaths(m_arguments, m_tool, &error))
    return completeLater(AiToolOutcome::Status::Failed, error);

  m_approval.tool = m_tool.name;
  m_approval.source = m_tool.source;
  m_approval.risk = m_tool.risk;
  m_approval.title = tr("Run %1").arg(m_tool.name);
  m_approval.detail =
      QString::fromUtf8(QJsonDocument(m_arguments).toJson()).trimmed();
  if (m_tool.prepare && !m_tool.prepare(m_arguments, &m_approval, &error))
    return completeLater(AiToolOutcome::Status::Failed, error);

  const bool asks = permission(m_tool) == AiSettings::Permission::Ask;
  m_autoApproved = asks && approvesItself();
  if (asks && !m_autoApproved) {
    m_approval.id = ++m_nextId;
    m_waiting = true;
    const int generation = m_generation;
    QTimer::singleShot(0, this, [this, generation]() {
      if (generation == m_generation && m_waiting)
        emit approvalRequested(m_approval);
    });
    return;
  }
  const int generation = m_generation;
  QTimer::singleShot(0, this, [this, generation]() {
    if (generation == m_generation && m_callback)
      start();
  });
}

void AiToolHost::approve(int id, const AiChangeSet &changes,
                         bool confirmedElevated) {
  if (!m_waiting || id != m_approval.id ||
      (m_approval.elevated && !confirmedElevated))
    return;
  m_waiting = false;
  if (!changes.isEmpty())
    m_approval.changes = changes;
  emit approvalClosed(id);
  m_elapsed.restart();
  start();
}

void AiToolHost::refuse(int id) {
  if (!m_waiting || id != m_approval.id)
    return;
  m_waiting = false;
  emit approvalClosed(id);
  complete(AiToolOutcome::Status::Refused, tr("The user did not allow this."));
}

void AiToolHost::start() {
  auto *run = new AiToolRun;
  run->setParent(this);
  run->arguments = m_arguments;
  run->changes = m_approval.changes;
  m_run = run;
  const int generation = m_generation;
  connect(run, &AiToolRun::finished, this,
          [this, run, generation](bool ok, const QString &text) {
            run->deleteLater();
            if (generation == m_generation && m_callback)
              complete(ok ? AiToolOutcome::Status::Ok
                          : AiToolOutcome::Status::Failed,
                       text);
          });
  if (m_tool.timeoutMs > 0) {
    const int timeout = m_tool.timeoutMs;
    QTimer::singleShot(timeout, run, [this, run, timeout]() {
      if (run->isDone())
        return;
      emit run->cancelled();
      run->finish(false, tr("Stopped after %1 seconds.").arg(timeout / 1000));
    });
  }
  // Copied: the tool may be removed while it runs.
  const auto body = m_tool.run;
  body(run);
}

void AiToolHost::cancel() {
  if (!isBusy())
    return;
  const bool waiting = m_waiting;
  m_waiting = false;
  if (waiting)
    emit approvalClosed(m_approval.id);
  if (m_run && !m_run->isDone()) {
    AiToolRun *run = m_run;
    run->m_done = true;
    emit run->cancelled();
    run->deleteLater();
  }
  complete(AiToolOutcome::Status::Cancelled, tr("Cancelled by the user."));
}

void AiToolHost::complete(AiToolOutcome::Status status, const QString &text,
                          bool malformed) {
  ++m_generation;
  AiToolOutcome outcome;
  outcome.status = status;
  outcome.malformed = malformed;
  outcome.text = AiRedactor::redact(AiRedactor::stripControls(text));
  if (outcome.text.size() > MaxOutputChars) {
    // The end matters as much as the start: build errors come last.
    const int half = MaxOutputChars / 2;
    const qsizetype dropped = outcome.text.size() - 2 * half;
    outcome.text = outcome.text.left(half) +
                   tr("\n[... %1 characters left out ...]\n").arg(dropped) +
                   outcome.text.right(half);
  }

  AiActivity entry;
  entry.time = QDateTime::currentDateTime();
  entry.tool = m_tool.name;
  entry.source = m_tool.source;
  entry.detail = AiRedactor::redact(
      m_approval.changes.isEmpty()
          ? QString::fromUtf8(
                QJsonDocument(m_arguments).toJson(QJsonDocument::Compact))
                .left(2000)
          : m_approval.title);
  static const char *names[] = {"ok", "failed", "refused", "cancelled"};
  entry.status = QLatin1String(names[int(status)]);
  if (m_autoApproved)
    entry.status += QLatin1String(", approved automatically");
  entry.elapsedMs = m_elapsed.elapsed();
  m_activity.append(entry);
  if (m_activity.size() > 500)
    m_activity.removeFirst();
  emit activityAdded(entry);

  Callback done = std::move(m_callback);
  m_callback = nullptr;
  if (done)
    done(outcome);
}
