#include "aichanges.h"

#include "../core/io/fileopenguard.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("AiChanges", text);
}

std::nullopt_t refuse(QString *error, const QString &message) {
  if (error)
    *error = message;
  return std::nullopt;
}

// Checks shared by both input formats, then adds the file.
bool addChange(AiChangeSet &set, const AiDocument &document,
               const QString &relative, AiFileChange::Kind kind,
               const QString &after, QString *error) {
  if (!AiPatch::isAcceptable(after, document.text, error))
    return false;
  for (const AiFileChange &other : std::as_const(set.files)) {
    if (other.path.compare(document.path, Qt::CaseInsensitive) == 0) {
      refuse(error, tr("%1 is listed more than once.").arg(relative));
      return false;
    }
  }
  if (kind == AiFileChange::Kind::Modify && after == document.text) {
    refuse(error, tr("The edit does not change %1.").arg(relative));
    return false;
  }
  AiFileChange change;
  change.kind = kind;
  change.path = document.path;
  change.relative = relative;
  change.before = document.text;
  change.baseRevision = document.revision;
  change.after = after;
  change.hadUnsavedChanges = document.modified;
  set.files.append(change);
  return true;
}

constexpr int kMaxFiles = 50;

} // namespace

QString AiChangeSet::diff() const {
  QString text;
  for (const AiFileChange &file : files)
    text += file.diff();
  return text;
}

void AiChangeSet::lineCounts(int *added, int *removed) const {
  *added = 0;
  *removed = 0;
  for (const AiFileChange &file : files) {
    for (const AiPatch::Hunk &hunk :
         AiPatch::diffHunks(file.before, file.after, 0)) {
      *added += hunk.newLines.size();
      *removed += hunk.oldLines.size();
    }
  }
}

std::optional<AiChangeSet> AiChanges::fromJson(const QJsonArray &entries,
                                               const AiWorkspace &workspace,
                                               const AiPathPolicy &policy,
                                               QString *error) {
  if (entries.isEmpty())
    return refuse(error, tr("There are no changes."));
  if (entries.size() > kMaxFiles)
    return refuse(
        error, tr("A change may not touch more than %1 files.").arg(kMaxFiles));
  AiChangeSet set;
  for (const QJsonValue &value : entries) {
    const QJsonObject entry = value.toObject();
    const auto target =
        policy.resolve(entry["path"].toString(), AiPathPolicy::Access::Write);
    if (!target.ok())
      return refuse(error, target.message);
    const AiDocument document = workspace.document(target.path);
    if (!document.ok())
      return refuse(error, document.error);
    const bool remove = entry["delete"].toBool();
    const bool content = entry["content"].isString();
    const bool edits = entry["edits"].isArray();
    if (int(remove) + int(content) + int(edits) != 1)
      return refuse(error, tr("%1 needs exactly one of \"edits\", "
                              "\"content\" and \"delete\".")
                               .arg(target.relative));
    auto kind = AiFileChange::Kind::Modify;
    QString after;
    if (remove) {
      if (!document.exists)
        return refuse(error, tr("%1 does not exist.").arg(target.relative));
      kind = AiFileChange::Kind::Delete;
    } else if (content) {
      if (!document.exists)
        kind = AiFileChange::Kind::Create;
      after = entry["content"].toString();
      after.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    } else {
      if (!document.exists)
        return refuse(error, tr("%1 does not exist. Use \"content\" to "
                                "create it.")
                                 .arg(target.relative));
      QList<AiPatch::Replacement> replacements;
      for (const QJsonValue &edit : entry["edits"].toArray()) {
        if (!edit["old_text"].isString() || !edit["new_text"].isString())
          return refuse(error, tr("Every edit needs \"old_text\" and "
                                  "\"new_text\"."));
        replacements.append(
            {edit["old_text"].toString(), edit["new_text"].toString()});
      }
      QString reason;
      const auto text =
          AiPatch::applyReplacements(document.text, replacements, &reason);
      if (!text)
        return refuse(error, target.relative + QLatin1String(": ") + reason);
      after = *text;
    }
    if (!addChange(set, document, target.relative, kind, after, error))
      return std::nullopt;
  }
  return set;
}

std::optional<AiChangeSet> AiChanges::fromPatch(const QString &patch,
                                                const AiWorkspace &workspace,
                                                const AiPathPolicy &policy,
                                                QString *error) {
  const auto files = AiPatch::parseUnified(patch, error);
  if (files.isEmpty())
    return std::nullopt;
  if (files.size() > kMaxFiles)
    return refuse(
        error, tr("A change may not touch more than %1 files.").arg(kMaxFiles));
  AiChangeSet set;
  for (const AiPatch::FilePatch &file : files) {
    const auto target = policy.resolve(file.path, AiPathPolicy::Access::Write);
    if (!target.ok())
      return refuse(error, target.message);
    const AiDocument document = workspace.document(target.path);
    if (!document.ok())
      return refuse(error, document.error);
    if (file.creates == document.exists)
      return refuse(error, (document.exists ? tr("%1 already exists.")
                                            : tr("%1 does not exist."))
                               .arg(target.relative));
    QString reason;
    const auto text = AiPatch::applyHunks(document.text, file.hunks, &reason);
    if (!text)
      return refuse(error, target.relative + QLatin1String(": ") + reason);
    if (file.deletes && !text->isEmpty())
      return refuse(error, tr("The patch deletes %1 but does not match all "
                              "of it.")
                               .arg(target.relative));
    const auto kind = file.creates   ? AiFileChange::Kind::Create
                      : file.deletes ? AiFileChange::Kind::Delete
                                     : AiFileChange::Kind::Modify;
    if (!addChange(set, document, target.relative, kind, *text, error))
      return std::nullopt;
  }
  return set;
}

std::optional<AiChangeSet> AiChanges::forDocument(const AiDocument &document,
                                                  const QString &relative,
                                                  const QString &newText,
                                                  QString *error) {
  AiChangeSet set;
  if (!addChange(set, document, relative, AiFileChange::Kind::Modify, newText,
                 error))
    return std::nullopt;
  return set;
}

bool AiChanges::isCurrent(const AiChangeSet &changes,
                          const AiWorkspace &workspace, QString *error) {
  for (const AiFileChange &file : changes.files) {
    const AiDocument now = workspace.document(file.path);
    if (now.exists != (file.kind != AiFileChange::Kind::Create) ||
        (now.exists && now.revision != file.baseRevision)) {
      refuse(error, tr("%1 has changed since the edit was prepared. Ask for "
                       "the change again.")
                        .arg(file.relative));
      return false;
    }
  }
  return true;
}

// --- Checkpoints -----------------------------------------------------------

namespace {

QString kindId(AiFileChange::Kind kind) {
  return kind == AiFileChange::Kind::Create   ? QStringLiteral("create")
         : kind == AiFileChange::Kind::Delete ? QStringLiteral("delete")
                                              : QStringLiteral("modify");
}

} // namespace

QJsonObject AiCheckpoint::toJson() const {
  QJsonArray list;
  for (const File &file : files)
    list.append(
        QJsonObject{{"kind", kindId(file.kind)},
                    {"path", file.relative},
                    {"before", file.before},
                    {"after", file.after},
                    {"bytes", QString::fromLatin1(file.bytes.toBase64())},
                    {"applied", file.applied}});
  return {{"id", id},      {"title", title},
          {"root", root},  {"created", created.toString(Qt::ISODateWithMs)},
          {"files", list}, {"reverted", reverted}};
}

AiCheckpoint AiCheckpoint::fromJson(const QJsonObject &object) {
  AiCheckpoint checkpoint;
  checkpoint.id = object["id"].toString();
  checkpoint.title = object["title"].toString();
  checkpoint.root = object["root"].toString();
  checkpoint.created =
      QDateTime::fromString(object["created"].toString(), Qt::ISODateWithMs);
  checkpoint.reverted = object["reverted"].toBool();
  for (const QJsonValue &value : object["files"].toArray()) {
    File file;
    const QString kind = value["kind"].toString();
    file.kind = kind == QLatin1String("create")   ? AiFileChange::Kind::Create
                : kind == QLatin1String("delete") ? AiFileChange::Kind::Delete
                                                  : AiFileChange::Kind::Modify;
    file.relative = value["path"].toString();
    file.before = value["before"].toString();
    file.after = value["after"].toString();
    file.bytes = QByteArray::fromBase64(value["bytes"].toString().toLatin1());
    file.applied = value["applied"].toBool();
    checkpoint.files.append(file);
  }
  return checkpoint;
}

AiCheckpointStore::AiCheckpointStore(const QString &folder)
    : m_folder(folder.isEmpty() ? QStandardPaths::writableLocation(
                                      QStandardPaths::AppDataLocation) +
                                      QStringLiteral("/ai/checkpoints")
                                : folder) {}

QString AiCheckpointStore::fileFor(const QString &id) const {
  // Ids are made here; anything else must not become a path.
  const QUuid uuid = QUuid::fromString(id);
  return uuid.isNull() ? QString()
                       : m_folder + QLatin1Char('/') +
                             uuid.toString(QUuid::WithoutBraces) +
                             QStringLiteral(".json");
}

bool AiCheckpointStore::save(const AiCheckpoint &checkpoint,
                             QString *error) const {
  const QString path = fileFor(checkpoint.id);
  QSaveFile file(path);
  if (path.isEmpty() || !QDir().mkpath(m_folder) ||
      !file.open(QIODevice::WriteOnly)) {
    if (error)
      *error = tr("Cannot save a checkpoint: %1").arg(file.errorString());
    return false;
  }
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  file.write(QJsonDocument(checkpoint.toJson()).toJson(QJsonDocument::Compact));
  if (!file.commit()) {
    if (error)
      *error = tr("Cannot save a checkpoint: %1").arg(file.errorString());
    return false;
  }
  prune();
  return true;
}

std::optional<AiCheckpoint> AiCheckpointStore::load(const QString &id) const {
  QFile file(fileFor(id));
  if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly))
    return std::nullopt;
  const auto checkpoint =
      AiCheckpoint::fromJson(QJsonDocument::fromJson(file.readAll()).object());
  if (checkpoint.id != id)
    return std::nullopt;
  return checkpoint;
}

QList<AiCheckpoint> AiCheckpointStore::list(const QString &root) const {
  QList<AiCheckpoint> result;
  const auto files = QDir(m_folder).entryInfoList({"*.json"}, QDir::Files);
  for (const QFileInfo &info : files) {
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
      continue;
    const auto checkpoint = AiCheckpoint::fromJson(
        QJsonDocument::fromJson(file.readAll()).object());
    if (!checkpoint.id.isEmpty() && checkpoint.root == root)
      result.append(checkpoint);
  }
  std::sort(result.begin(), result.end(),
            [](const AiCheckpoint &a, const AiCheckpoint &b) {
              return a.created > b.created;
            });
  return result;
}

void AiCheckpointStore::clear() const {
  QDir folder(m_folder);
  for (const QString &name : folder.entryList({"*.json"}, QDir::Files))
    folder.remove(name);
}

void AiCheckpointStore::prune() const {
  QDir folder(m_folder);
  const QStringList names =
      folder.entryList({"*.json"}, QDir::Files, QDir::Time);
  for (const QString &name : names.mid(MaxCheckpoints))
    folder.remove(name);
}

// --- Applying and reverting ------------------------------------------------

AiApplyResult AiTransaction::apply(const AiChangeSet &changes) {
  AiApplyResult result;
  if (changes.isEmpty()) {
    result.error = tr("There is nothing to apply.");
    return result;
  }
  // Everything is checked before anything is written. The paths are resolved
  // again: a folder may have been replaced by a link in the meantime.
  for (const AiFileChange &file : changes.files) {
    const auto target =
        m_policy.resolve(file.relative, AiPathPolicy::Access::Write);
    if (!target.ok() || target.path != file.path) {
      result.error =
          target.ok() ? tr("%1 now refers to another file.").arg(file.relative)
                      : target.message;
      return result;
    }
  }
  if (!AiChanges::isCurrent(changes, m_workspace, &result.error))
    return result;

  AiCheckpoint checkpoint;
  checkpoint.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  checkpoint.title = changes.title;
  checkpoint.root = m_policy.root();
  checkpoint.created = QDateTime::currentDateTimeUtc();
  for (const AiFileChange &file : changes.files) {
    AiCheckpoint::File saved;
    saved.kind = file.kind;
    saved.relative = file.relative;
    saved.before = file.before;
    saved.after = file.after;
    QFile disk(file.path);
    if (disk.open(QIODevice::ReadOnly))
      saved.bytes = disk.readAll();
    checkpoint.files.append(saved);
  }
  if (!m_store.save(checkpoint, &result.error))
    return result;

  qsizetype done = 0;
  for (; done < changes.files.size(); ++done) {
    const AiFileChange &file = changes.files[done];
    const bool written =
        file.kind == AiFileChange::Kind::Delete
            ? m_workspace.remove(file.path, file.baseRevision, &result.error)
            : m_workspace.write(file.path, file.after, file.baseRevision,
                                &result.error);
    if (!written)
      break;
    checkpoint.files[done].applied = true;
  }
  if (done == changes.files.size()) {
    result.ok = true;
    result.checkpointId = checkpoint.id;
    QString ignored;
    m_store.save(checkpoint, &ignored);
    return result;
  }

  if (result.error.isEmpty())
    result.error = tr("Cannot write %1.").arg(changes.files[done].relative);
  for (qsizetype i = done; i-- > 0;) {
    const auto outcome = revertFile(checkpoint.files[i]);
    if (outcome.state == AiRevertOutcome::State::Restored)
      checkpoint.files[i].applied = false;
    else
      result.needsRecovery = true;
  }
  QString ignored;
  m_store.save(checkpoint, &ignored);
  if (result.needsRecovery) {
    result.checkpointId = checkpoint.id;
    result.error += QLatin1Char(' ') +
                    tr("Some files could not be put back; their original "
                       "text is in the checkpoint.");
  } else {
    result.error += QLatin1Char(' ') + tr("No files were changed.");
  }
  return result;
}

AiRevertOutcome AiTransaction::revertFile(const AiCheckpoint::File &file) {
  AiRevertOutcome outcome;
  outcome.relative = file.relative;
  const auto fail = [&outcome](AiRevertOutcome::State state,
                               const QString &message) {
    outcome.state = state;
    outcome.message = message;
    return outcome;
  };
  const auto target =
      m_policy.resolve(file.relative, AiPathPolicy::Access::Write);
  if (!target.ok())
    return fail(AiRevertOutcome::State::Failed, target.message);
  const AiDocument now = m_workspace.document(target.path);
  if (!now.ok())
    return fail(AiRevertOutcome::State::Failed, now.error);

  QString error;
  if (file.kind == AiFileChange::Kind::Delete) {
    if (now.exists)
      return now.text == file.before
                 ? outcome
                 : fail(AiRevertOutcome::State::Conflict,
                        tr("A new file with this name exists."));
    QDir().mkpath(QFileInfo(target.path).absolutePath());
    if (!FileOpenGuard::writeFileAtomically(target.path, file.bytes, &error))
      return fail(AiRevertOutcome::State::Failed, error);
    return outcome;
  }
  if (file.kind == AiFileChange::Kind::Create) {
    if (!now.exists)
      return outcome;
    if (now.text != file.after)
      return fail(AiRevertOutcome::State::Conflict,
                  tr("You have edited this new file, so it was kept."));
    if (!m_workspace.remove(target.path, now.revision, &error))
      return fail(AiRevertOutcome::State::Failed, error);
    return outcome;
  }
  if (!now.exists)
    return fail(AiRevertOutcome::State::Conflict,
                tr("The file no longer exists."));
  if (now.text == file.before)
    return outcome;
  QString restored = file.before;
  if (now.text != file.after) {
    // The user has worked on the file since: undo just the model's lines.
    const auto merged = AiPatch::applyHunks(
        now.text, AiPatch::diffHunks(file.after, file.before), &error);
    if (!merged)
      return fail(AiRevertOutcome::State::Conflict,
                  tr("Your later edits overlap with this change, so the file "
                     "was left as it is."));
    restored = *merged;
    outcome.state = AiRevertOutcome::State::Merged;
    outcome.message = tr("Your later edits were kept.");
  }
  if (!m_workspace.write(target.path, restored, now.revision, &error))
    return fail(AiRevertOutcome::State::Failed, error);
  return outcome;
}

QList<AiRevertOutcome> AiTransaction::revert(const QString &checkpointId) {
  QList<AiRevertOutcome> outcomes;
  auto checkpoint = m_store.load(checkpointId);
  if (!checkpoint || checkpoint->root != m_policy.root())
    return {{QString(), AiRevertOutcome::State::Failed,
             tr("The checkpoint no longer exists.")}};
  bool complete = true;
  for (qsizetype i = checkpoint->files.size(); i-- > 0;) {
    if (!checkpoint->files[i].applied)
      continue;
    const auto outcome = revertFile(checkpoint->files[i]);
    if (outcome.state == AiRevertOutcome::State::Restored ||
        outcome.state == AiRevertOutcome::State::Merged)
      checkpoint->files[i].applied = false;
    else
      complete = false;
    outcomes.prepend(outcome);
  }
  checkpoint->reverted = complete;
  QString ignored;
  m_store.save(*checkpoint, &ignored);
  return outcomes;
}
