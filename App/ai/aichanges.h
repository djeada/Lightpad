#ifndef AICHANGES_H
#define AICHANGES_H

#include "aipatch.h"
#include "aipathpolicy.h"
#include "aiworkspace.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>

// One file of a proposed change, tied to the text it was made against.
struct AiFileChange {
  enum class Kind { Create, Modify, Delete };
  Kind kind = Kind::Modify;
  QString path;
  QString relative;
  QByteArray baseRevision; // Empty for a new file.
  QString before;
  QString after;
  bool hadUnsavedChanges = false;

  QString diff(int context = 3) const {
    return AiPatch::unifiedDiff(before, after, relative, context,
                                kind == Kind::Create, kind == Kind::Delete);
  }
};

struct AiChangeSet {
  QString title;
  QList<AiFileChange> files;
  bool isEmpty() const { return files.isEmpty(); }
  QString diff() const;
  void lineCounts(int *added, int *removed) const;
};

namespace AiChanges {

// Builds a change set from a model's edits. Each entry names a "path" and
// has one of: "edits" ([{old_text, new_text}]), "content" (a whole new
// file), or "delete": true. No value, with an explanation, if any entry is
// not acceptable; nothing is written.
std::optional<AiChangeSet> fromJson(const QJsonArray &entries,
                                    const AiWorkspace &workspace,
                                    const AiPathPolicy &policy, QString *error);
// The same from a unified diff.
std::optional<AiChangeSet> fromPatch(const QString &patch,
                                     const AiWorkspace &workspace,
                                     const AiPathPolicy &policy,
                                     QString *error);
// A new version of one whole document.
std::optional<AiChangeSet> forDocument(const AiDocument &document,
                                       const QString &relative,
                                       const QString &newText, QString *error);

// Whether every file is still what the change set was made against.
bool isCurrent(const AiChangeSet &changes, const AiWorkspace &workspace,
               QString *error);

} // namespace AiChanges

// The state of the files before a change was applied, kept on this computer
// until it is pushed out by newer ones. Independent of Git: no commits,
// stashes or index changes are made.
struct AiCheckpoint {
  struct File {
    AiFileChange::Kind kind = AiFileChange::Kind::Modify;
    QString relative;
    QString before;
    QString after;
    QByteArray bytes; // The original file, to restore a deleted one.
    bool applied = false;
  };
  QString id;
  QString title;
  QString root;
  QDateTime created;
  QList<File> files;
  bool reverted = false;

  QJsonObject toJson() const;
  static AiCheckpoint fromJson(const QJsonObject &object);
};

class AiCheckpointStore {
public:
  // An empty folder means the application's data folder.
  explicit AiCheckpointStore(const QString &folder = QString());

  bool save(const AiCheckpoint &checkpoint, QString *error) const;
  std::optional<AiCheckpoint> load(const QString &id) const;
  // Newest first.
  QList<AiCheckpoint> list(const QString &root) const;
  void clear() const;

  static constexpr int MaxCheckpoints = 50;

private:
  void prune() const;
  QString fileFor(const QString &id) const;
  QString m_folder;
};

struct AiApplyResult {
  bool ok = false;
  QString error;
  QString checkpointId;
  // Set when a failed change could not be undone completely; the checkpoint
  // still has the original text.
  bool needsRecovery = false;
};

struct AiRevertOutcome {
  enum class State {
    Restored,
    Merged,   // Later edits elsewhere in the file were kept.
    Conflict, // Later edits overlap; the file was left alone.
    Failed
  };
  QString relative;
  State state = State::Restored;
  QString message;
};

class AiTransaction {
public:
  AiTransaction(AiWorkspace &workspace, const AiPathPolicy &policy,
                const AiCheckpointStore &store)
      : m_workspace(workspace), m_policy(policy), m_store(store) {}

  // Writes all files or none. A checkpoint is saved before the first write.
  AiApplyResult apply(const AiChangeSet &changes);
  // Takes back only what the checkpoint's change did.
  QList<AiRevertOutcome> revert(const QString &checkpointId);

private:
  AiRevertOutcome revertFile(const AiCheckpoint::File &file);

  AiWorkspace &m_workspace;
  const AiPathPolicy &m_policy;
  const AiCheckpointStore &m_store;
};

#endif
