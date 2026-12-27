#include "recentfilesmanager.h"
#include <QDir>
#include <QFileInfo>

RecentFilesManager::RecentFilesManager(QObject *parent)
    : QObject(parent), m_maxFiles(DEFAULT_MAX_FILES) {
  load();
}

RecentFilesManager::~RecentFilesManager() = default;

void RecentFilesManager::addFile(const QString &filePath) {
  if (filePath.isEmpty()) {
    return;
  }

  QFileInfo fileInfo(filePath);
  QString absolutePath = fileInfo.absoluteFilePath();

  load();
  m_recentFiles.removeAll(absolutePath);

  m_recentFiles.prepend(absolutePath);

  while (m_recentFiles.size() > m_maxFiles) {
    m_recentFiles.removeLast();
  }

  save();
  emit recentFilesChanged();
}

void RecentFilesManager::removeFile(const QString &filePath) {
  QFileInfo fileInfo(filePath);
  QString absolutePath = fileInfo.absoluteFilePath();

  load();
  if (m_recentFiles.removeAll(absolutePath) > 0) {
    save();
    emit recentFilesChanged();
  }
}

void RecentFilesManager::retargetPaths(const QString &oldPath,
                                       const QString &newPath) {
  const QString oldRoot = QDir::cleanPath(oldPath);
  const QString newRoot = QDir::cleanPath(newPath);
  if (oldPath.isEmpty() || newPath.isEmpty() || oldRoot == newRoot) {
    return;
  }

  load();
  bool changed = false;
  for (QStringList *paths : {&m_recentFiles, &m_recentProjects}) {
    for (QString &path : *paths) {
      if (path == oldRoot || path.startsWith(oldRoot + '/')) {
        path = newRoot + path.mid(oldRoot.size());
        changed = true;
      }
    }
    paths->removeDuplicates();
  }
  if (changed) {
    save();
    emit recentFilesChanged();
  }
}

void RecentFilesManager::addProject(const QString &folderPath) {
  if (folderPath.isEmpty()) {
    return;
  }
  const QString path =
      QDir::cleanPath(QFileInfo(folderPath).absoluteFilePath());
  load();
  if (m_recentProjects.value(0) == path) {
    return;
  }
  m_recentProjects.removeAll(path);
  m_recentProjects.prepend(path);
  while (m_recentProjects.size() > MAX_PROJECTS) {
    m_recentProjects.removeLast();
  }
  save();
  emit recentFilesChanged();
}

QStringList RecentFilesManager::recentProjects() const {
  QStringList existing;
  for (const QString &path : m_recentProjects) {
    if (QFileInfo(path).isDir()) {
      existing.append(path);
    }
  }
  return existing;
}

QStringList RecentFilesManager::recentFiles() const {

  QStringList existingFiles;
  for (const QString &file : m_recentFiles) {
    if (QFileInfo::exists(file)) {
      existingFiles.append(file);
    }
  }
  return existingFiles;
}

void RecentFilesManager::clearAll() {
  m_recentFiles.clear();
  m_recentProjects.clear();
  save();
  emit recentFilesChanged();
}

int RecentFilesManager::maxFiles() const { return m_maxFiles; }

void RecentFilesManager::setMaxFiles(int max) {
  load();
  m_maxFiles = qMax(1, max);

  while (m_recentFiles.size() > m_maxFiles) {
    m_recentFiles.removeLast();
  }

  save();
}

bool RecentFilesManager::contains(const QString &filePath) const {
  QFileInfo fileInfo(filePath);
  QString absolutePath = fileInfo.absoluteFilePath();
  return m_recentFiles.contains(absolutePath);
}

// Another window may have changed the lists, so load them before each change.
void RecentFilesManager::load() {
  QSettings settings("Lightpad", "Lightpad");
  m_recentFiles = settings.value("recentFiles/files").toStringList();
  m_recentProjects = settings.value("recentFiles/projects").toStringList();
  m_maxFiles =
      settings.value("recentFiles/maxFiles", DEFAULT_MAX_FILES).toInt();
}

void RecentFilesManager::save() {
  QSettings settings("Lightpad", "Lightpad");
  settings.setValue("recentFiles/files", m_recentFiles);
  settings.setValue("recentFiles/projects", m_recentProjects);
  settings.setValue("recentFiles/maxFiles", m_maxFiles);
}
