#ifndef AICHATHISTORY_H
#define AICHATHISTORY_H

#include "aiconversation.h"

// Conversations of a project, on this computer only. What the user and the
// model wrote is kept; file contents, tool output and credentials are not.
class AiChatHistory {
public:
  struct Summary {
    QString id;
    QString title;
    QDateTime changed;
  };

  explicit AiChatHistory(const QString &folder = QString());

  static QString newId();
  bool save(const QString &project, const QString &id,
            const QList<AiEntry> &entries) const;
  QList<AiEntry> load(const QString &project, const QString &id) const;
  QList<Summary> list(const QString &project) const; // Newest first.
  bool remove(const QString &project, const QString &id) const;
  bool clearProject(const QString &project) const;
  bool clearAll() const;

  static constexpr int MaxChats = 100;

private:
  QString folderFor(const QString &project) const;
  QString fileFor(const QString &project, const QString &id) const;
  QString m_folder;
};

#endif
