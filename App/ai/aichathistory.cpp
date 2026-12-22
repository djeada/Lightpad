#include "aichathistory.h"

#include "airedactor.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

AiChatHistory::AiChatHistory(const QString &folder)
    : m_folder(folder.isEmpty() ? QStandardPaths::writableLocation(
                                      QStandardPaths::AppDataLocation) +
                                      QStringLiteral("/ai/chats")
                                : folder) {}

QString AiChatHistory::newId() {
  return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString AiChatHistory::folderFor(const QString &project) const {
  return m_folder + QLatin1Char('/') +
         QString::fromLatin1(QCryptographicHash::hash(
                                 project.toUtf8(), QCryptographicHash::Sha256)
                                 .toHex()
                                 .left(24));
}

QString AiChatHistory::fileFor(const QString &project,
                               const QString &id) const {
  const QUuid uuid = QUuid::fromString(id);
  return uuid.isNull() ? QString()
                       : folderFor(project) + QLatin1Char('/') +
                             uuid.toString(QUuid::WithoutBraces) +
                             QStringLiteral(".json");
}

bool AiChatHistory::save(const QString &project, const QString &id,
                         const QList<AiEntry> &entries) const {
  const QString path = fileFor(project, id);
  if (path.isEmpty() || entries.isEmpty() || !QDir().mkpath(folderFor(project)))
    return false;
  QString title;
  QJsonArray list;
  for (AiEntry entry : entries) {
    entry.text = AiRedactor::redact(entry.text);
    entry.detail = AiRedactor::redact(entry.detail);
    if (title.isEmpty() && entry.kind == AiEntry::Kind::User)
      title = entry.text.simplified().left(80);
    list.append(entry.toJson());
  }
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  file.write(QJsonDocument(QJsonObject{{"title", title}, {"entries", list}})
                 .toJson(QJsonDocument::Compact));
  if (!file.commit())
    return false;
  QDir folder(folderFor(project));
  const QStringList names =
      folder.entryList({"*.json"}, QDir::Files, QDir::Time);
  for (const QString &name : names.mid(MaxChats))
    folder.remove(name);
  return true;
}

QList<AiEntry> AiChatHistory::load(const QString &project,
                                   const QString &id) const {
  QList<AiEntry> entries;
  QFile file(fileFor(project, id));
  if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly))
    return entries;
  const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
  for (const QJsonValue &value : document["entries"].toArray())
    entries.append(AiEntry::fromJson(value.toObject()));
  return entries;
}

QList<AiChatHistory::Summary>
AiChatHistory::list(const QString &project) const {
  QList<Summary> result;
  const auto files = QDir(folderFor(project))
                         .entryInfoList({"*.json"}, QDir::Files, QDir::Time);
  for (const QFileInfo &info : files) {
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
      continue;
    const QString title =
        QJsonDocument::fromJson(file.readAll())["title"].toString();
    result.append({info.completeBaseName(), title, info.lastModified()});
  }
  return result;
}

bool AiChatHistory::remove(const QString &project, const QString &id) const {
  const QString path = fileFor(project, id);
  return !path.isEmpty() && (!QFile::exists(path) || QFile::remove(path));
}

bool AiChatHistory::clearProject(const QString &project) const {
  return QDir(folderFor(project)).removeRecursively();
}

bool AiChatHistory::clearAll() const {
  return QDir(m_folder).removeRecursively();
}
