#ifndef AICONVERSATION_H
#define AICONVERSATION_H

#include "aicontext.h"
#include "aiservice.h"
#include "aitestrunner.h"
#include "aitools.h"

#include <QElapsedTimer>

// One visible entry of a conversation.
struct AiEntry {
  enum class Kind { User, Assistant, Tool, Note };
  enum class Status { Running, Ok, Failed, Refused, Cancelled };
  Kind kind = Kind::Note;
  Status status = Status::Ok;
  QString text;
  QString tool;   // Tool entries: its name; `text` is the result.
  QString detail; // Tool entries: what was asked for.
  QList<AiContextItem> references; // User entries: what was sent along.
  QString checkpointId;            // Set when files were changed.
  QString model;                   // Assistant entries.
  AiUsage usage;
  QDateTime time;
  qint64 elapsedMs = 0;

  QJsonObject toJson() const;
  static AiEntry fromJson(const QJsonObject &object);
};

// A chat with a model, with or without tools. With tools it is an agent: the
// model's calls go through the tool host until it answers without one, a
// limit is reached, or the user refuses something.
class AiConversation : public QObject {
  Q_OBJECT
public:
  enum class State { Idle, Answering, RunningTool, WaitingForApproval, Paused };
  enum class Mode { Chat, Agent };

  // `tools` may be null; then only Mode::Chat works.
  AiConversation(AiService &service, AiToolHost *tools,
                 QObject *parent = nullptr);
  ~AiConversation() override;

  State state() const { return m_state; }
  bool isBusy() const { return m_state != State::Idle; }
  Mode mode() const { return m_mode; }
  const QList<AiEntry> &entries() const { return m_entries; }

  // While an agent is working, the text is a correction that it sees before
  // its next step.
  void send(const QString &text, const AiContextBundle &context, Mode mode);
  bool canRegenerate() const;
  void regenerate();
  void stop();
  void pause(); // After the current step.
  void resume();
  bool isPausing() const { return m_pauseRequested; }
  void clear();

  // Shown text of an earlier session. The model does not get it back, since
  // the context that went with it was not kept.
  void restore(const QList<AiEntry> &entries);

  // Test-guided repair: after every applied edit the target is run again,
  // until it passes, fails the same way twice, or `attempts` are used up.
  void setRepairTarget(AiTestRunner *runner, const AiTestTarget &target,
                       const QString &workspace, int attempts,
                       const QByteArray &firstSignature = {});
  bool isRepairing() const { return m_runner; }

  // Called by propose_edit once a change is on disk.
  void noteApplied(const QString &checkpointId);
  QStringList checkpoints() const;

  // Lets the model look things up in the project during a chat. It can only
  // read. Without tool support it gets what is in the message, as before.
  void setChatReads(bool on) { m_chatReads = on; }

  // Whether tool calls are written as text because the model has no
  // built-in support for them.
  bool usesTextTools() const { return m_textTools; }
  int stepsUsed() const { return m_steps; }
  qint64 workingMs() const;

  // The call a model without tool support wrote in its answer.
  static std::optional<AiToolCall> parseTextCall(const QString &answer);
  // Some models with tool support, such as Qwen2.5-Coder, still write their
  // calls as JSON text, sometimes several in one answer. They count if the
  // answer ends with one and all of them can be read and name a tool in
  // `names`; `before` gets the text around them.
  static QList<AiToolCall> parseStrayCalls(const QString &answer,
                                           const QStringList &names,
                                           QString *before);

signals:
  void stateChanged();
  void entryAdded(int index);
  void entryChanged(int index);
  void entryRemoved(); // The last one.
  void textStreamed(int index, const QString &text);
  void cleared();
  // Everything the last send() started has ended.
  void finished();

private:
  void setState(State state);
  int addEntry(AiEntry entry);
  void addNote(const QString &text, AiEntry::Status status);
  void step();
  void onAnswer(const AiResult &result);
  void runNextCall();
  void onToolDone(const AiToolOutcome &outcome);
  void appendToolResult(const AiToolCall &call, const QString &text);
  void verify(const AiToolCall &call, const QString &text);
  void end(const QString &note = QString(),
           AiEntry::Status status = AiEntry::Status::Ok);
  QString limitReached() const;
  QList<AiMessage> prompt() const;
  QString systemPrompt() const;
  bool isAgent() const { return m_mode == Mode::Agent; }
  bool usesTools() const { return m_tools && (isAgent() || m_reading); }
  AiTask task() const { return isAgent() ? AiTask::Agent : AiTask::Chat; }
  // A chat still gets its answer when looking things up does not work out.
  bool answerWithoutTools();

  AiService &m_service;
  AiToolHost *m_tools;
  State m_state = State::Idle;
  Mode m_mode = Mode::Chat;
  bool m_chatReads = false;
  bool m_reading = false; // This chat message may use the reading tools.
  QList<AiEntry> m_entries;
  QList<AiMessage> m_messages;
  QStringList m_corrections;
  QPointer<AiReply> m_reply;
  int m_answer = -1; // Entry being written to.
  int m_toolEntry = -1;
  QList<AiToolCall> m_calls;
  int m_generation = 0;
  bool m_pauseRequested = false;
  bool m_textTools = false;

  int m_steps = 0;
  int m_malformed = 0;
  QHash<QByteArray, int> m_repeats;
  QElapsedTimer m_clock; // Runs while the agent works, not while it waits.
  qint64 m_worked = 0;

  QPointer<AiTestRunner> m_runner;
  AiTestTarget m_target;
  QString m_targetWorkspace;
  QByteArray m_lastSignature;
  int m_attempts = 0;
  int m_maxAttempts = 0;
  bool m_applied = false;
};

#endif
