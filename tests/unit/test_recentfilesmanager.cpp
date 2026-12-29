#include "core/recentfilesmanager.h"
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest/QtTest>
#include <memory>

class TestRecentFilesManager : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void testManagerCreation();
  void testAddFile();
  void testRemoveFile();
  void testClearAll();
  void testMaxFiles();
  void testContains();
  void testRenamingKeepsTheOrder();
  void testProjects();
  void testWindowsShareTheList();
  void testChangingLimitPreservesOtherWindowsHistory();

private:
  RecentFilesManager *m_manager;
  QStringList m_tempFiles;
};

void TestRecentFilesManager::initTestCase() {
  m_manager = new RecentFilesManager(nullptr);
  m_manager->clearAll();

  for (int i = 0; i < 5; ++i) {
    QTemporaryFile *tempFile = new QTemporaryFile();
    tempFile->setAutoRemove(false);
    if (tempFile->open()) {
      m_tempFiles.append(tempFile->fileName());
    }
    delete tempFile;
  }
}

void TestRecentFilesManager::cleanupTestCase() {
  m_manager->clearAll();
  delete m_manager;

  for (const QString &file : m_tempFiles) {
    QFile::remove(file);
  }
}

void TestRecentFilesManager::testManagerCreation() {
  QVERIFY(m_manager != nullptr);
}

void TestRecentFilesManager::testAddFile() {
  m_manager->clearAll();

  if (!m_tempFiles.isEmpty()) {
    m_manager->addFile(m_tempFiles[0]);
    QVERIFY(m_manager->recentFiles().contains(m_tempFiles[0]));
  }
}

void TestRecentFilesManager::testRemoveFile() {
  m_manager->clearAll();

  if (!m_tempFiles.isEmpty()) {
    m_manager->addFile(m_tempFiles[0]);
    m_manager->removeFile(m_tempFiles[0]);
    QVERIFY(!m_manager->contains(m_tempFiles[0]));
  }
}

void TestRecentFilesManager::testClearAll() {
  if (m_tempFiles.size() >= 2) {
    m_manager->addFile(m_tempFiles[0]);
    m_manager->addFile(m_tempFiles[1]);
    m_manager->clearAll();
    QCOMPARE(m_manager->recentFiles().size(), 0);
  }
}

void TestRecentFilesManager::testMaxFiles() {
  m_manager->clearAll();
  m_manager->setMaxFiles(3);
  QCOMPARE(m_manager->maxFiles(), 3);

  for (int i = 0; i < qMin(5, m_tempFiles.size()); ++i) {
    m_manager->addFile(m_tempFiles[i]);
  }

  QVERIFY(m_manager->recentFiles().size() <= 3);
}

void TestRecentFilesManager::testContains() {
  m_manager->clearAll();

  if (!m_tempFiles.isEmpty()) {
    m_manager->addFile(m_tempFiles[0]);
    QVERIFY(m_manager->contains(m_tempFiles[0]));
    QVERIFY(!m_manager->contains("/nonexistent/file.txt"));
  }
}

void TestRecentFilesManager::testRenamingKeepsTheOrder() {
  QTemporaryDir dir;
  QVERIFY(QDir(dir.path()).mkpath("new"));
  for (const char *name : {"new/a.txt", "new/b.txt", "c.txt"}) {
    QFile file(dir.filePath(name));
    QVERIFY(file.open(QIODevice::WriteOnly));
  }
  m_manager->clearAll();
  m_manager->addFile(dir.filePath("old/a.txt"));
  m_manager->addFile(dir.filePath("c.txt"));
  m_manager->addFile(dir.filePath("old/b.txt"));
  m_manager->retargetPaths(dir.filePath("old"), dir.filePath("new"));
  QCOMPARE(m_manager->recentFiles(),
           (QStringList{dir.filePath("new/b.txt"), dir.filePath("c.txt"),
                        dir.filePath("new/a.txt")}));
}

void TestRecentFilesManager::testProjects() {
  QTemporaryDir first, second;
  m_manager->clearAll();
  m_manager->addProject(first.path());
  m_manager->addProject(second.path() + '/');
  m_manager->addProject(first.path());
  QCOMPARE(m_manager->recentProjects(),
           (QStringList{first.path(), second.path()}));
  QVERIFY(second.remove());
  QCOMPARE(m_manager->recentProjects(), QStringList{first.path()});
  QCOMPARE(RecentFilesManager().recentProjects(), QStringList{first.path()});
}

void TestRecentFilesManager::testWindowsShareTheList() {
  m_manager->clearAll();
  auto other = std::make_unique<RecentFilesManager>();
  m_manager->addFile(m_tempFiles[0]);
  other->addFile(m_tempFiles[1]);
  other.reset();
  QCOMPARE(RecentFilesManager().recentFiles(),
           (QStringList{m_tempFiles[1], m_tempFiles[0]}));
}

void TestRecentFilesManager::testChangingLimitPreservesOtherWindowsHistory() {
  QTemporaryDir project;
  QVERIFY(project.isValid());

  m_manager->clearAll();
  m_manager->setMaxFiles(3);
  RecentFilesManager other;

  other.addProject(project.path());
  other.addFile(m_tempFiles[0]);
  other.addFile(m_tempFiles[1]);

  m_manager->setMaxFiles(1);

  RecentFilesManager fresh;
  QCOMPARE(fresh.recentProjects(), QStringList{project.path()});
  QCOMPARE(fresh.recentFiles(), QStringList{m_tempFiles[1]});
  QCOMPARE(fresh.maxFiles(), 1);
}

QTEST_MAIN(TestRecentFilesManager)
#include "test_recentfilesmanager.moc"
