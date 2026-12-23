#ifndef RECENTFILESMANAGER_H
#define RECENTFILESMANAGER_H

#include <QObject>
#include <QSettings>
#include <QStringList>

class RecentFilesManager : public QObject {
  Q_OBJECT

public:
  explicit RecentFilesManager(QObject *parent = nullptr);
  ~RecentFilesManager();

  void addFile(const QString &filePath);

  void removeFile(const QString &filePath);

  // Follows a renamed file or folder without changing the order.
  void retargetPaths(const QString &oldPath, const QString &newPath);

  QStringList recentFiles() const;

  void addProject(const QString &folderPath);

  QStringList recentProjects() const;

  void clearAll();

  int maxFiles() const;

  void setMaxFiles(int max);

  bool contains(const QString &filePath) const;

signals:

  void recentFilesChanged();

private:
  void load();
  void save();

  QStringList m_recentFiles;
  QStringList m_recentProjects;
  int m_maxFiles;
  static const int DEFAULT_MAX_FILES = 20;
  static const int MAX_PROJECTS = 10;
};

#endif
