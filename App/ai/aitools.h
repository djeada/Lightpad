#ifndef AITOOLS_H
#define AITOOLS_H

#include "aichanges.h"
#include "aisettings.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <functional>

enum class AiRisk {
  ReadOnly, // Looks at the project.
  Write,    // Changes files.
  Execute   // Runs programs or reaches other systems.
};

// What the user is asked before a tool runs.
struct AiApproval {
  int id = 0;
  QString tool;
  QString source;
  AiRisk risk = AiRisk::Execute;
  QString title;
  QString detail; // The exact command, or the arguments.
  AiChangeSet changes;
  // Beyond what the tool normally does, such as SQL that changes data. Needs
  // a second, explicit confirmation.
  bool elevated = false;
  QString warning;
};

// A running tool. The tool calls finish() once, at any time; anything after
// that, or after a cancellation, is ignored.
class AiToolRun : public QObject {
  Q_OBJECT
public:
  QJsonObject arguments;
  AiChangeSet changes; // As approved.

  void finish(bool ok, const QString &text);
  bool isDone() const { return m_done; }

signals:
  void finished(bool ok, const QString &text);
  // The user stopped it or it took too long: end the work.
  void cancelled();

private:
  friend class AiToolHost;
  bool m_done = false;
};

struct AiTool {
  QString name;
  QString description;
  // JSON Schema of the arguments. A string with "format": "workspace-path"
  // is checked against the path rules before the tool sees it, and replaced
  // by the canonical path relative to the project.
  QJsonObject parameters;
  AiRisk risk = AiRisk::Execute;
  // Shares something the user has to agree to, even though it only reads.
  bool sensitive = false;
  // Finds or reads something in the project. Chat may use these, and only
  // these. Set by the built-in tools; others cannot claim it.
  bool readsProject = false;
  int timeoutMs = 30000;
  // Runs on the main thread and must not block it.
  std::function<void(AiToolRun *)> run;
  // Optional: fills in what the user will see, or explains why the call is
  // not possible. Must not change anything.
  std::function<bool(const QJsonObject &, AiApproval *, QString *error)>
      prepare;
  QString source = QStringLiteral("builtin");
};

struct AiToolOutcome {
  enum class Status { Ok, Failed, Refused, Cancelled };
  Status status = Status::Failed;
  QString text; // For the model: bounded and without credentials.
  // The call was not usable: unknown tool, bad arguments.
  bool malformed = false;
};

struct AiActivity {
  QDateTime time;
  QString tool;
  QString source;
  QString detail;
  QString status;
  qint64 elapsedMs = 0;
};

// The one place where tools are run. Permissions, argument checks, path
// rules, time and size limits apply to every tool the same way, whether it
// is built in or comes from a plugin or an MCP server.
class AiToolHost : public QObject {
  Q_OBJECT
public:
  using PolicyFactory = std::function<AiPathPolicy()>;
  using Callback = std::function<void(const AiToolOutcome &)>;

  explicit AiToolHost(PolicyFactory policy, QObject *parent = nullptr);
  ~AiToolHost() override;

  // Refuses names that are taken or not plain identifiers.
  bool add(const AiTool &tool, QString *error = nullptr);
  void removeSource(const QString &source);
  const AiTool *find(const QString &name) const;
  QList<AiTool> tools() const { return m_tools; }
  // What the model gets: everything, or only the built-in tools that read
  // the project. A call to any other tool is then rejected.
  enum class Scope { All, ReadProject };
  void setScope(Scope scope) { m_scope = scope; }

  // Those the model may be told about.
  QList<AiToolDefinition> definitions() const;

  void
  setPermissions(const QMap<QString, AiSettings::Permission> &permissions) {
    m_permissions = permissions;
  }
  // The user's choice, but never less than "ask" for tools that write, run
  // programs or come from an extension.
  AiSettings::Permission permission(const AiTool &tool) const;
  static AiSettings::Permission defaultPermission(const AiTool &tool);

  // Which questions are answered with yes on the user's behalf. What an
  // extension offers, what shares database content, anything elevated and
  // each tool the user set to "ask" is always asked. A tool that is off
  // stays off.
  using AutoApprove = AiSettings::AutoApprove;
  void setAutoApprove(AutoApprove what) { m_autoApprove = what; }
  AutoApprove autoApprove() const { return m_autoApprove; }
  // Whether setAutoApprove() can apply to a tool at all.
  static bool canApprove(const AiTool &tool);
  // While a test runs after every edit, an edit also runs code.
  void setEditsRunCode(bool on) { m_editsRunCode = on; }
  // Whether the last call that needed an approval got it that way.
  bool wasAutoApproved() const { return m_autoApproved; }

  // One call at a time; `done` is never called from within invoke().
  void invoke(const AiToolCall &call, Callback done);
  bool isBusy() const { return bool(m_callback); }
  bool isWaiting() const { return m_waiting; }
  // Answers approvalRequested. The change set may have been reduced. An
  // elevated approval is ignored unless it was confirmed as such.
  void approve(int id, const AiChangeSet &changes = {},
               bool confirmedElevated = false);
  void refuse(int id);
  void cancel();

  const QList<AiActivity> &activity() const { return m_activity; }

  static constexpr int MaxOutputChars = 24000;
  static bool validate(const QJsonValue &value, const QJsonObject &schema,
                       QString *error, int depth = 0);

signals:
  void approvalRequested(const AiApproval &approval);
  void approvalClosed(int id);
  void activityAdded(const AiActivity &activity);

private:
  void start();
  void complete(AiToolOutcome::Status status, const QString &text,
                bool malformed = false);
  void completeLater(AiToolOutcome::Status status, const QString &text,
                     bool malformed = false);
  bool checkPaths(QJsonObject &arguments, const AiTool &tool, QString *error);
  bool approvesItself() const;
  bool inScope(const AiTool &tool) const;

  PolicyFactory m_policy;
  QList<AiTool> m_tools;
  QMap<QString, AiSettings::Permission> m_permissions;
  QList<AiActivity> m_activity;

  Callback m_callback;
  AiTool m_tool;
  AiApproval m_approval;
  QJsonObject m_arguments;
  QPointer<AiToolRun> m_run;
  Scope m_scope = Scope::All;
  AutoApprove m_autoApprove = AutoApprove::Nothing;
  bool m_editsRunCode = false;
  bool m_autoApproved = false;
  bool m_waiting = false;
  int m_nextId = 0;
  int m_generation = 0;
  QElapsedTimer m_elapsed;
};

Q_DECLARE_METATYPE(AiApproval)

#endif
