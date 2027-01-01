#include "git/gitintegration.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

class TestGitIntegration : public QObject {
  Q_OBJECT

private slots:
  void testPatchesHaveContextWhateverTheConfiguration();
  void testFailedMergeSaysWhy();
  void testRewritingLeavesAnOpenRebaseAlone();
  void testRewordKeepsLinesWithHashes();
  void testBlameSummaryReportsNewestCommit();
  void initTestCase();
  void cleanupTestCase();
  void testInvalidRepository();
  void testRejectsInvalidGitMetadata();
  void testFindRepository();
  void testGetStatus();
  void testStageFile();
  void testUnstageFile();
  void testCommit();
  void testGetBranches();
  void testCreateBranch();
  void testCheckoutCommit();
  void testCreateBranchFromCommit();
  void testGetDiffLines();
  void testGetFileDiffStagedAndUnstaged();
  void testWordDiffCommand();

  void testInitRepository();
  void testRemoteOperations();
  void testStashOperationsExtended();
  void testMergeConflictDetection();

  void testMergeBranch();
  void testStash();
  void testStashList();
  void testStashPopApply();
  void testGetRemotes();

  void testCommitAmend();
  void testDiscardAllChanges();

  void testRevertCommit();
  void testResetToCommit();
  void testRewordCommit();
  void testCherryPick();

  void testDropCommit();
  void testSquashCommits();
  void testMoveCommitToBranch();

  void testGetCommitLogPage();
  void testGetCommitLogPageAsync();
  void testGetCommitRefsMap();
  void testRepositoryFingerprint();
  void testExternalChangesDetected();

  void testDropHeadKeepsUncommittedWork();
  void testDropOlderCommitInPathWithSpaces();
  void testDropCommitRefusesCommitOffBranch();
  void testSquashRequiresRunEndingAtHead();
  void testMoveCommitRefusesDetachedHead();
  void testStatusAndConflictsWithUnusualPaths();
  void testMergeInProgressInLinkedWorktree();
  void testDiffKeepsTrailingWhitespace();
  void testRestoreFileFromHead();
  void testBranchesIgnoreDetachedHead();
  void testCommitFileStatsWithRename();
  void testRewordOlderCommit();
  void testErrorsSayWhy();

private:
  QTemporaryDir m_tempDir;
  QString m_repoPath;

  bool runGitCommand(const QStringList &args);
  bool runGitCommandAt(const QString &path, const QStringList &args);
  void createTestFile(const QString &fileName, const QString &content);
  QString makeRepo(const QString &name);
  QString gitOutputAt(const QString &path, const QStringList &args);
  QString commitFileAt(const QString &path, const QString &fileName,
                       const QString &content, const QString &message);
};

void TestGitIntegration::initTestCase() {
  QVERIFY(m_tempDir.isValid());
  m_repoPath = m_tempDir.path() + "/test_repo";

  QDir dir;
  QVERIFY(dir.mkpath(m_repoPath));

  QVERIFY(runGitCommand({"init"}));

  QVERIFY(runGitCommand({"config", "user.email", "test@test.com"}));
  QVERIFY(runGitCommand({"config", "user.name", "Test User"}));

  createTestFile("initial.txt", "Initial content\n");
  QVERIFY(runGitCommand({"add", "initial.txt"}));
  QVERIFY(runGitCommand({"commit", "-m", "Initial commit"}));
}

void TestGitIntegration::cleanupTestCase() {}

bool TestGitIntegration::runGitCommand(const QStringList &args) {
  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", args);

  if (!process.waitForFinished(GIT_COMMAND_TIMEOUT_MS)) {
    return false;
  }

  return process.exitCode() == 0;
}

void TestGitIntegration::createTestFile(const QString &fileName,
                                        const QString &content) {
  QFile file(m_repoPath + "/" + fileName);
  file.open(QIODevice::WriteOnly);
  file.write(content.toUtf8());
  file.close();
}

void TestGitIntegration::testInvalidRepository() {
  GitIntegration git;

  QVERIFY(!git.setRepositoryPath("/nonexistent/path"));
  QVERIFY(!git.isValidRepository());
  QVERIFY(git.repositoryPath().isEmpty());
}

void TestGitIntegration::testFindRepository() {
  GitIntegration git;

  QVERIFY(git.setRepositoryPath(m_repoPath));
  QVERIFY(git.isValidRepository());
  QCOMPARE(git.repositoryPath(), m_repoPath);

  QString filePath = m_repoPath + "/initial.txt";
  GitIntegration git2;
  QVERIFY(git2.setRepositoryPath(filePath));
  QVERIFY(git2.isValidRepository());
  QCOMPARE(git2.repositoryPath(), m_repoPath);

  QDir dir(m_repoPath);
  dir.mkdir("subdir");
  QString subdirPath = m_repoPath + "/subdir";
  GitIntegration git3;
  QVERIFY(git3.setRepositoryPath(subdirPath));
  QVERIFY(git3.isValidRepository());
  QCOMPARE(git3.repositoryPath(), m_repoPath);
}

void TestGitIntegration::testGetStatus() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("untracked.txt", "Untracked content\n");

  QList<GitFileInfo> status = git.getStatus();

  bool foundUntracked = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "untracked.txt") {
      QCOMPARE(file.workTreeStatus, GitFileStatus::Untracked);
      foundUntracked = true;
      break;
    }
  }
  QVERIFY(foundUntracked);

  QFile::remove(m_repoPath + "/untracked.txt");
}

void TestGitIntegration::testStageFile() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("to_stage.txt", "Content to stage\n");

  QVERIFY(git.stageFile("to_stage.txt"));

  QList<GitFileInfo> status = git.getStatus();
  bool foundStaged = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "to_stage.txt") {
      QCOMPARE(file.indexStatus, GitFileStatus::Added);
      foundStaged = true;
      break;
    }
  }
  QVERIFY(foundStaged);

  runGitCommand({"reset", "HEAD", "to_stage.txt"});
  QFile::remove(m_repoPath + "/to_stage.txt");
}

void TestGitIntegration::testUnstageFile() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("to_unstage.txt", "Content\n");
  runGitCommand({"add", "to_unstage.txt"});

  QVERIFY(git.unstageFile("to_unstage.txt"));

  QList<GitFileInfo> status = git.getStatus();
  bool foundUnstaged = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "to_unstage.txt") {

      QCOMPARE(file.indexStatus, GitFileStatus::Untracked);
      QCOMPARE(file.workTreeStatus, GitFileStatus::Untracked);
      foundUnstaged = true;
      break;
    }
  }
  QVERIFY(foundUnstaged);

  QFile::remove(m_repoPath + "/to_unstage.txt");
}

void TestGitIntegration::testCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("to_commit.txt", "Content to commit\n");
  QVERIFY(git.stageFile("to_commit.txt"));

  QVERIFY(git.commit("Test commit message"));

  QList<GitFileInfo> status = git.getStatus();
  bool foundFile = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "to_commit.txt") {
      foundFile = true;
      break;
    }
  }

  QVERIFY(!foundFile);

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastCommitMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastCommitMsg, "Test commit message");
}

void TestGitIntegration::testGetBranches() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QList<GitBranchInfo> branches = git.getBranches();

  QVERIFY(!branches.isEmpty());

  bool foundCurrent = false;
  for (const GitBranchInfo &branch : branches) {
    if (branch.isCurrent) {
      foundCurrent = true;
      break;
    }
  }
  QVERIFY(foundCurrent);
}

void TestGitIntegration::testCreateBranch() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString originalBranch = git.currentBranch();

  QVERIFY(git.createBranch("test-feature-branch", true));
  QCOMPARE(git.currentBranch(), "test-feature-branch");

  QVERIFY(git.checkoutBranch(originalBranch));
  QCOMPARE(git.currentBranch(), originalBranch);

  QVERIFY(git.deleteBranch("test-feature-branch"));
}

void TestGitIntegration::testCheckoutCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString originalBranch = git.currentBranch();

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  QVERIFY(process.waitForFinished(GIT_COMMAND_TIMEOUT_MS));
  QString commitHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QVERIFY(!commitHash.isEmpty());

  QVERIFY(git.checkoutCommit(commitHash));

  process.start("git", {"rev-parse", "HEAD"});
  QVERIFY(process.waitForFinished(GIT_COMMAND_TIMEOUT_MS));
  QString headHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(headHash, commitHash);

  QString branchName = git.currentBranch();
  QVERIFY(branchName == "HEAD" || branchName == "detached HEAD" ||
          branchName.contains("HEAD"));

  if (!originalBranch.isEmpty()) {
    QVERIFY(git.checkoutBranch(originalBranch));
  }
}

void TestGitIntegration::testCreateBranchFromCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString originalBranch = git.currentBranch();

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  QVERIFY(process.waitForFinished(GIT_COMMAND_TIMEOUT_MS));
  QString commitHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QVERIFY(!commitHash.isEmpty());

  const QString branchName = "commit-context-branch";
  QVERIFY(git.createBranchFromCommit(branchName, commitHash, true));
  QCOMPARE(git.currentBranch(), branchName);

  if (!originalBranch.isEmpty()) {
    QVERIFY(git.checkoutBranch(originalBranch));
  } else {
    QVERIFY(git.checkoutBranch("master") || git.checkoutBranch("main"));
  }
  QVERIFY(git.deleteBranch(branchName));
}

void TestGitIntegration::testGetDiffLines() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString filePath = m_repoPath + "/initial.txt";
  QFile file(filePath);
  file.open(QIODevice::WriteOnly);
  file.write("Modified content\nNew line\n");
  file.close();

  QList<GitDiffLineInfo> diffLines = git.getDiffLines(filePath);

  QCOMPARE(diffLines.size(), 2);
  QCOMPARE(diffLines.first().type, GitDiffLineInfo::Type::Modified);
  QCOMPARE(diffLines.last().lineNumber, 2);

  QVERIFY(runGitCommand({"checkout", "--", "initial.txt"}));
  createTestFile("added.txt", QStringLiteral("@@ -12,0 +55,2 @@\n") +
                                  QStringLiteral("line\n").repeated(9999));
  QVERIFY(runGitCommand({"add", "added.txt"}));
  const auto added = git.getDiffLines(m_repoPath + "/added.txt");
  QCOMPARE(added.size(), 10000);
  for (int i = 0; i < added.size(); ++i) {
    QCOMPARE(added.at(i).lineNumber, i + 1);
    QCOMPARE(added.at(i).type, GitDiffLineInfo::Type::Added);
  }
  QVERIFY(runGitCommand({"rm", "-f", "added.txt"}));
}

void TestGitIntegration::testGetFileDiffStagedAndUnstaged() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString stagedFile = "staged_diff.txt";
  QString unstagedFile = "initial.txt";

  createTestFile(stagedFile, "Staged content\n");
  QVERIFY(git.stageFile(stagedFile));

  runGitCommand({"add", unstagedFile});
  runGitCommand({"commit", "-m", "Add initial.txt for unstaged diff test",
                 "--only", unstagedFile});

  createTestFile(unstagedFile, "Modified content\n");

  QString stagedDiff = git.getFileDiff(stagedFile, true);
  QVERIFY(!stagedDiff.trimmed().isEmpty());
  QVERIFY(stagedDiff.contains("Staged content"));

  QString unstagedDiff = git.getFileDiff(unstagedFile, false);
  QVERIFY(!unstagedDiff.trimmed().isEmpty());
  QVERIFY(unstagedDiff.contains("Modified content"));

  runGitCommand({"rm", "--cached", stagedFile});
  QFile::remove(m_repoPath + "/" + stagedFile);
  runGitCommand({"checkout", "--", unstagedFile});
}

void TestGitIntegration::testWordDiffCommand() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString filePath = m_repoPath + "/initial.txt";
  QFile file(filePath);
  file.open(QIODevice::WriteOnly);
  file.write("Word diff base\n");
  file.close();
  QVERIFY(runGitCommand({"add", "initial.txt"}));
  QVERIFY(runGitCommand({"commit", "-m", "Base for word diff"}));

  file.open(QIODevice::WriteOnly);
  file.write("Word diff updated\n");
  file.close();

  QString diff = git.executeWordDiff(
      {"diff", "--word-diff", "--color=never", "--", "initial.txt"});
  QVERIFY(!diff.trimmed().isEmpty());
  QVERIFY(diff.contains("{+updated+}"));

  runGitCommand({"checkout", "--", "initial.txt"});
}

bool TestGitIntegration::runGitCommandAt(const QString &path,
                                         const QStringList &args) {
  QProcess process;
  process.setWorkingDirectory(path);
  process.start("git", args);

  if (!process.waitForFinished(GIT_COMMAND_TIMEOUT_MS)) {
    return false;
  }

  return process.exitCode() == 0;
}

void TestGitIntegration::testInitRepository() {

  QString newRepoPath = m_tempDir.path() + "/new_repo";
  QDir dir;
  QVERIFY(dir.mkpath(newRepoPath));

  GitIntegration git;

  QVERIFY(!git.setRepositoryPath(newRepoPath));

  QVERIFY(git.initRepository(newRepoPath));

  QVERIFY(git.isValidRepository());
  QCOMPARE(git.repositoryPath(), newRepoPath);

  QFile file(newRepoPath + "/test.txt");
  file.open(QIODevice::WriteOnly);
  file.write("Test content\n");
  file.close();

  runGitCommandAt(newRepoPath, {"config", "user.email", "test@test.com"});
  runGitCommandAt(newRepoPath, {"config", "user.name", "Test User"});

  QVERIFY(git.stageFile("test.txt"));
  QVERIFY(git.commit("Initial commit"));
}

void TestGitIntegration::testRejectsInvalidGitMetadata() {
  const QString fake = m_tempDir.path() + "/empty-git-directory";
  QVERIFY(QDir().mkpath(fake + "/.git"));
  GitIntegration git;
  QVERIFY(!git.setRepositoryPath(fake));
  QVERIFY(!git.isValidRepository());

  const QString broken = m_tempDir.path() + "/broken-gitfile";
  QVERIFY(QDir().mkpath(broken));
  QFile file(broken + "/.git");
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("gitdir: does-not-exist\n");
  file.close();
  QVERIFY(!git.setRepositoryPath(broken));
#ifndef Q_OS_WIN
  const QString spaced = m_tempDir.path() + "/valid with trailing space ";
  QVERIFY(QDir().mkpath(spaced));
  QVERIFY(runGitCommandAt(spaced, {"init"}));
  QVERIFY(git.setRepositoryPath(spaced));
  QCOMPARE(git.repositoryPath(), spaced);
#endif
}

void TestGitIntegration::testRemoteOperations() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QList<GitRemoteInfo> remotes = git.getRemotes();

  QVERIFY(git.addRemote("test-origin", "https://github.com/test/repo.git"));

  remotes = git.getRemotes();
  bool foundRemote = false;
  for (const GitRemoteInfo &remote : remotes) {
    if (remote.name == "test-origin") {
      QCOMPARE(remote.fetchUrl, QString("https://github.com/test/repo.git"));
      foundRemote = true;
      break;
    }
  }
  QVERIFY(foundRemote);

  QVERIFY(git.removeRemote("test-origin"));

  remotes = git.getRemotes();
  foundRemote = false;
  for (const GitRemoteInfo &remote : remotes) {
    if (remote.name == "test-origin") {
      foundRemote = true;
      break;
    }
  }
  QVERIFY(!foundRemote);
}

void TestGitIntegration::testStashOperationsExtended() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("stash_test.txt", "Content to stash\n");
  QVERIFY(git.stageFile("stash_test.txt"));

  QVERIFY(git.stash("Test stash message"));

  QList<GitFileInfo> status = git.getStatus();
  bool foundFile = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "stash_test.txt") {
      foundFile = true;
      break;
    }
  }
  QVERIFY(!foundFile);

  QList<GitStashEntry> stashes = git.getStashList();
  QVERIFY(!stashes.isEmpty());

  QVERIFY(stashes.size() >= 1);

  QVERIFY(git.stashPop(0));

  status = git.getStatus();
  foundFile = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "stash_test.txt") {
      foundFile = true;
      break;
    }
  }
  QVERIFY(foundFile);

  runGitCommand({"reset", "HEAD", "stash_test.txt"});
  QFile::remove(m_repoPath + "/stash_test.txt");
}

void TestGitIntegration::testMergeConflictDetection() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QVERIFY(!git.hasMergeConflicts());
  QVERIFY(git.getConflictedFiles().isEmpty());

  QString originalBranch = git.currentBranch();

  QVERIFY(git.createBranch("conflict-test-branch", true));

  QFile file(m_repoPath + "/initial.txt");
  file.open(QIODevice::WriteOnly);
  file.write("Feature branch content\n");
  file.close();

  QVERIFY(git.stageFile("initial.txt"));
  QVERIFY(git.commit("Feature branch change"));

  QVERIFY(git.checkoutBranch(originalBranch));

  file.open(QIODevice::WriteOnly);
  file.write("Original branch content\n");
  file.close();

  QVERIFY(git.stageFile("initial.txt"));
  QVERIFY(git.commit("Original branch change"));

  bool mergeSuccess = git.mergeBranch("conflict-test-branch");

  if (!mergeSuccess) {

    QVERIFY(git.hasMergeConflicts() || git.isMergeInProgress());

    if (git.isMergeInProgress()) {
      git.abortMerge();
    }
  }

  git.deleteBranch("conflict-test-branch", true);

  QProcess checkProcess;
  checkProcess.setWorkingDirectory(m_repoPath);
  checkProcess.start("git", {"rev-list", "--count", "HEAD"});
  checkProcess.waitForFinished(GIT_COMMAND_TIMEOUT_MS);
  int commitCount =
      QString::fromUtf8(checkProcess.readAllStandardOutput()).trimmed().toInt();

  if (commitCount > 1) {
    runGitCommand({"checkout", "HEAD~1", "--", "initial.txt"});
    runGitCommand({"reset", "--hard", "HEAD~1"});
  } else {

    runGitCommand({"checkout", "HEAD", "--", "initial.txt"});
  }
}

void TestGitIntegration::testMergeBranch() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QString originalBranch = git.currentBranch();

  QVERIFY(git.createBranch("merge-test-branch", true));
  createTestFile("merge_test.txt", "Merge test content\n");
  QVERIFY(git.stageFile("merge_test.txt"));
  QVERIFY(git.commit("Add merge test file"));

  QVERIFY(git.checkoutBranch(originalBranch));

  QVERIFY(git.mergeBranch("merge-test-branch"));

  QFileInfo mergedFile(m_repoPath + "/merge_test.txt");
  QVERIFY(mergedFile.exists());

  QVERIFY(git.deleteBranch("merge-test-branch"));
}

void TestGitIntegration::testStash() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("stash_test.txt", "Stash test content\n");
  QVERIFY(git.stageFile("stash_test.txt"));

  QVERIFY(git.stash("Test stash message", false));

  QList<GitFileInfo> status = git.getStatus();
  bool foundStashFile = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "stash_test.txt") {
      foundStashFile = true;
      break;
    }
  }
  QVERIFY(!foundStashFile);

  QList<GitStashEntry> stashes = git.stashList();
  QVERIFY(!stashes.isEmpty());

  QVERIFY(git.stashPop(0));

  runGitCommand({"reset", "HEAD", "stash_test.txt"});
  QFile::remove(m_repoPath + "/stash_test.txt");
}

void TestGitIntegration::testStashList() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("stash_list_test.txt", "Stash list test\n");
  QVERIFY(git.stageFile("stash_list_test.txt"));
  QVERIFY(git.stash("First stash"));

  createTestFile("stash_list_test2.txt", "Stash list test 2\n");
  QVERIFY(git.stageFile("stash_list_test2.txt"));
  QVERIFY(git.stash("Second stash"));

  QList<GitStashEntry> stashes = git.stashList();
  QVERIFY(stashes.size() >= 2);

  bool foundFirst = false;
  bool foundSecond = false;
  for (const GitStashEntry &entry : stashes) {
    if (entry.message.contains("First stash"))
      foundFirst = true;
    if (entry.message.contains("Second stash"))
      foundSecond = true;
  }
  QVERIFY(foundFirst);
  QVERIFY(foundSecond);

  QVERIFY(git.stashClear());
  stashes = git.stashList();
  QVERIFY(stashes.isEmpty());
}

void TestGitIntegration::testStashPopApply() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("stash_pop_test.txt", "Stash pop test\n");
  QVERIFY(git.stageFile("stash_pop_test.txt"));
  QVERIFY(git.stash("Pop test stash"));

  QVERIFY(git.stashApply(0));

  QList<GitFileInfo> status = git.getStatus();
  bool foundFile = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "stash_pop_test.txt") {
      QCOMPARE(file.indexStatus, GitFileStatus::Added);
      foundFile = true;
      break;
    }
  }
  QVERIFY(foundFile);

  QList<GitStashEntry> stashes = git.stashList();
  QVERIFY(!stashes.isEmpty());

  QVERIFY(git.stashDrop(0));

  runGitCommand({"reset", "HEAD", "stash_pop_test.txt"});
  QFile::remove(m_repoPath + "/stash_pop_test.txt");
}

void TestGitIntegration::testGetRemotes() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QList<GitRemoteInfo> remotes = git.getRemotes();
  QVERIFY(remotes.isEmpty());

  runGitCommand({"remote", "add", "origin", "https://example.com/repo.git"});

  remotes = git.getRemotes();
  QVERIFY(!remotes.isEmpty());
  bool foundOrigin = false;
  for (const GitRemoteInfo &remote : remotes) {
    if (remote.name == "origin") {
      foundOrigin = true;
      break;
    }
  }
  QVERIFY(foundOrigin);

  runGitCommand({"remote", "remove", "origin"});
}

void TestGitIntegration::testCommitAmend() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("amend_test.txt", "Original content\n");
  QVERIFY(git.stageFile("amend_test.txt"));
  QVERIFY(git.commit("Original commit message"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastMsg, "Original commit message");

  QVERIFY(git.commitAmend("Amended commit message"));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  lastMsg = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastMsg, "Amended commit message");

  createTestFile("amend_test.txt", "Updated content\n");
  QVERIFY(git.stageFile("amend_test.txt"));
  QVERIFY(git.commitAmend());

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  lastMsg = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastMsg, "Amended commit message");

  process.start("git", {"show", "HEAD:amend_test.txt"});
  process.waitForFinished();
  QString fileContent =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(fileContent, "Updated content");
}

void TestGitIntegration::testDiscardAllChanges() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("discard_all_test.txt", "Original content\n");
  QVERIFY(git.stageFile("discard_all_test.txt"));
  QVERIFY(git.commit("Add discard all test file"));

  createTestFile("discard_all_test.txt", "Modified content for discard test\n");

  QList<GitFileInfo> status = git.getStatus();
  bool foundModified = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "discard_all_test.txt") {
      QCOMPARE(file.workTreeStatus, GitFileStatus::Modified);
      foundModified = true;
      break;
    }
  }
  QVERIFY(foundModified);

  QVERIFY(git.discardAllChanges());

  status = git.getStatus();
  foundModified = false;
  for (const GitFileInfo &file : status) {
    if (file.filePath == "discard_all_test.txt" &&
        file.workTreeStatus == GitFileStatus::Modified) {
      foundModified = true;
      break;
    }
  }
  QVERIFY(!foundModified);
}

void TestGitIntegration::testRevertCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("revert_test.txt", "Content to revert\n");
  QVERIFY(git.stageFile("revert_test.txt"));
  QVERIFY(git.commit("Commit to revert"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString commitHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QFile file(m_repoPath + "/revert_test.txt");
  QVERIFY(file.exists());

  QVERIFY(git.revertCommit(commitHash));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QVERIFY(lastMsg.startsWith("Revert"));

  QVERIFY(!git.revertCommit(""));
}

void TestGitIntegration::testResetToCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString baseHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  createTestFile("reset_test.txt", "Reset content\n");
  QVERIFY(git.stageFile("reset_test.txt"));
  QVERIFY(git.commit("Commit for reset test"));

  QVERIFY(git.resetToCommit(baseHash, "soft"));

  QList<GitFileInfo> status = git.getStatus();
  bool foundStaged = false;
  for (const GitFileInfo &f : status) {
    if (f.filePath == "reset_test.txt" &&
        f.indexStatus == GitFileStatus::Added) {
      foundStaged = true;
      break;
    }
  }
  QVERIFY(foundStaged);

  QVERIFY(git.commit("Re-commit after soft reset"));

  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString newBase =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  createTestFile("reset_test2.txt", "Reset content 2\n");
  QVERIFY(git.stageFile("reset_test2.txt"));
  QVERIFY(git.commit("Another commit for reset"));

  QVERIFY(git.resetToCommit(newBase, "mixed"));

  status = git.getStatus();
  bool foundUnstaged = false;
  for (const GitFileInfo &f : status) {
    if (f.filePath == "reset_test2.txt") {
      foundUnstaged = true;
      break;
    }
  }
  QVERIFY(foundUnstaged);

  QVERIFY(!git.resetToCommit("", "soft"));
  QVERIFY(!git.resetToCommit(baseHash, "invalid"));
}

void TestGitIntegration::testRewordCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QVERIFY(git.stageAll());
  QVERIFY(git.commit("Original message for reword"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString headHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QVERIFY(git.rewordCommit(headHash, "Reworded message"));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastMsg, "Reworded message");

  QVERIFY(!git.rewordCommit("", "Some message"));
  QVERIFY(!git.rewordCommit(headHash, ""));
}

void TestGitIntegration::testCherryPick() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("cherry_main.txt", "Main branch content\n");
  QVERIFY(git.stageFile("cherry_main.txt"));
  QVERIFY(git.commit("Main branch commit"));

  QVERIFY(git.createBranch("cherry-test-branch", true));

  createTestFile("cherry_branch.txt", "Branch content\n");
  QVERIFY(git.stageFile("cherry_branch.txt"));
  QVERIFY(git.commit("Branch commit to cherry-pick"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString cherryHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QVERIFY(git.checkoutBranch("master"));

  QVERIFY(git.cherryPick(cherryHash));

  QFile file(m_repoPath + "/cherry_branch.txt");
  QVERIFY(file.exists());
}

void TestGitIntegration::testDropCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("drop_test.txt", "Content to drop\n");
  QVERIFY(git.stageFile("drop_test.txt"));
  QVERIFY(git.commit("Commit to drop"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString headHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QVERIFY(git.dropCommit(headHash));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QVERIFY(lastMsg != "Commit to drop");

  QVERIFY(!git.dropCommit(""));
}

void TestGitIntegration::testSquashCommits() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  createTestFile("squash1.txt", "First squash content\n");
  QVERIFY(git.stageFile("squash1.txt"));
  QVERIFY(git.commit("Squash commit 1"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString hash1 = QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  createTestFile("squash2.txt", "Second squash content\n");
  QVERIFY(git.stageFile("squash2.txt"));
  QVERIFY(git.commit("Squash commit 2"));

  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString hash2 = QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QStringList hashes = {hash1, hash2};
  QVERIFY(git.squashCommits(hashes, "Squashed result"));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString lastMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(lastMsg, "Squashed result");

  QVERIFY(!git.squashCommits({"single"}, "msg"));
  QVERIFY(!git.squashCommits(hashes, ""));
}

void TestGitIntegration::testMoveCommitToBranch() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QVERIFY(runGitCommand({"checkout", "-b", "move-source"}));

  createTestFile("move_test.txt", "Content to move\n");
  QVERIFY(git.stageFile("move_test.txt"));
  QVERIFY(git.commit("Commit to move"));

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  QString moveHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QVERIFY(runGitCommand({"branch", "move-target", "HEAD~1"}));

  QVERIFY(git.moveCommitToBranch(moveHash, "move-target"));

  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString currentMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QVERIFY(currentMsg != "Commit to move");

  QVERIFY(git.checkoutBranch("move-target"));
  process.start("git", {"log", "-1", "--pretty=%s"});
  process.waitForFinished();
  QString targetMsg =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  QCOMPARE(targetMsg, "Commit to move");

  QVERIFY(!git.moveCommitToBranch("", "some-branch"));
  QVERIFY(!git.moveCommitToBranch(moveHash, ""));
}

void TestGitIntegration::testGetCommitLogPage() {

  QTemporaryDir pagingDir;
  QVERIFY(pagingDir.isValid());
  const QString repoPath = pagingDir.path() + "/paging_repo";
  QVERIFY(QDir().mkpath(repoPath));

  auto gitAt = [&repoPath](const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(repoPath);
    process.start("git", args);
    process.waitForFinished(GIT_COMMAND_TIMEOUT_MS);
    return process.exitCode() == 0;
  };

  QVERIFY(gitAt({"init"}));
  QVERIFY(gitAt({"config", "user.email", "test@test.com"}));
  QVERIFY(gitAt({"config", "user.name", "Test User"}));

  const int totalCommits = 12;
  for (int i = 0; i < totalCommits; ++i) {
    QFile file(repoPath + QString("/file%1.txt").arg(i));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QString("content %1\n").arg(i).toUtf8());
    file.close();
    QVERIFY(gitAt({"add", "."}));
    QVERIFY(gitAt({"commit", "-m", QString("Commit %1").arg(i)}));
  }

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repoPath));

  const QList<GitCommitInfo> page1 = git.getCommitLogPage({}, 0, 5);
  const QList<GitCommitInfo> page2 = git.getCommitLogPage({}, 5, 5);
  const QList<GitCommitInfo> page3 = git.getCommitLogPage({}, 10, 5);
  const QList<GitCommitInfo> page4 = git.getCommitLogPage({}, 12, 5);

  QCOMPARE(page1.size(), 5);
  QCOMPARE(page2.size(), 5);
  QCOMPARE(page3.size(), 2);
  QVERIFY(page4.isEmpty());

  QSet<QString> seen;
  const QList<QList<GitCommitInfo>> allPages = {page1, page2, page3};
  QString previousHash;
  for (const QList<GitCommitInfo> &page : allPages) {
    for (const GitCommitInfo &c : page) {
      QVERIFY(!seen.contains(c.hash));
      seen.insert(c.hash);
      if (!previousHash.isEmpty()) {
        QCOMPARE(c.hash, previousHash);
      }
      previousHash = c.parents.value(0);
    }
  }
  QVERIFY(previousHash.isEmpty());
  QCOMPARE(seen.size(), totalCommits);

  QCOMPARE(page1.last().parents.first(), page2.first().hash);
  QCOMPARE(page2.last().parents.first(), page3.first().hash);

  QVERIFY(git.getCommitLogPage({}, -1, 5).isEmpty());
  QCOMPARE(git.getCommitLogPage({}, 0, 100).size(), totalCommits);
}

void TestGitIntegration::testGetCommitLogPageAsync() {
  QTemporaryDir asyncDir;
  QVERIFY(asyncDir.isValid());
  const QString repoPath = asyncDir.path() + "/async_repo";
  QVERIFY(QDir().mkpath(repoPath));

  auto gitAt = [&repoPath](const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(repoPath);
    process.start("git", args);
    process.waitForFinished(GIT_COMMAND_TIMEOUT_MS);
    return process.exitCode() == 0;
  };

  QVERIFY(gitAt({"init"}));
  QVERIFY(gitAt({"config", "user.email", "test@test.com"}));
  QVERIFY(gitAt({"config", "user.name", "Test User"}));
  QFile seed(repoPath + "/seed.txt");
  QVERIFY(seed.open(QIODevice::WriteOnly));
  seed.write("seed\n");
  seed.close();
  QVERIFY(gitAt({"add", "."}));
  QVERIFY(gitAt({"commit", "-m", "seed"}));

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repoPath));

  QEventLoop loop;
  QList<GitCommitInfo> received;
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);

  git.getCommitLogPageAsync({}, 0, 50, [&](QList<GitCommitInfo> page) {
    received = page;
    loop.quit();
  });
  loop.exec();

  QCOMPARE(received.size(), 1);
  QCOMPARE(received.first().subject, QString("seed"));
}

void TestGitIntegration::testGetCommitRefsMap() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));

  QVERIFY(runGitCommand({"tag", "test-tag-v1", "HEAD"}));
  QVERIFY(runGitCommand({"branch", "refs-test-branch"}));

  const QMap<QString, QList<GitRefDecoration>> refs = git.getCommitRefsMap();
  QVERIFY(!refs.isEmpty());

  QProcess process;
  process.setWorkingDirectory(m_repoPath);
  process.start("git", {"rev-parse", "HEAD"});
  process.waitForFinished();
  const QString headHash =
      QString::fromUtf8(process.readAllStandardOutput()).trimmed();

  QVERIFY(refs.contains(headHash));

  bool sawTag = false;
  bool sawLocalBranch = false;
  bool sawRemote = false;
  bool sawHeadMarker = false;

  const QList<GitRefDecoration> decorations = refs.value(headHash);
  for (const GitRefDecoration &decoration : decorations) {
    if (decoration.kind == GitRefDecoration::Kind::Tag &&
        decoration.name == "test-tag-v1") {
      sawTag = true;
    }
    if (decoration.kind == GitRefDecoration::Kind::LocalBranch &&
        decoration.name == "refs-test-branch") {
      sawLocalBranch = true;
    }
    if (decoration.kind == GitRefDecoration::Kind::RemoteBranch) {
      sawRemote = true;
    }
    if (decoration.isHead &&
        decoration.kind == GitRefDecoration::Kind::LocalBranch) {
      sawHeadMarker = true;
    }
  }

  QVERIFY(sawTag);
  QVERIFY(sawLocalBranch);
  Q_UNUSED(sawRemote);
  QVERIFY(sawHeadMarker);
}

namespace {
bool gitIn(const QString &path, const QStringList &args) {
  QProcess process;
  process.setWorkingDirectory(path);
  process.start("git", args);
  process.waitForFinished(GIT_COMMAND_TIMEOUT_MS);
  return process.exitStatus() == QProcess::NormalExit &&
         process.exitCode() == 0;
}

void writeFile(const QString &path, const QByteArray &content) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(content);
}

bool initSeededRepo(const QString &path) {
  if (!QDir().mkpath(path) || !gitIn(path, {"init", "-b", "main"}) ||
      !gitIn(path, {"config", "user.email", "test@test.com"}) ||
      !gitIn(path, {"config", "user.name", "Test User"})) {
    return false;
  }
  writeFile(path + "/a.txt", "one\n");
  return gitIn(path, {"add", "."}) && gitIn(path, {"commit", "-m", "seed"});
}
} // namespace

void TestGitIntegration::testRepositoryFingerprint() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString repo = dir.path() + "/fp_repo";
  QVERIFY(initSeededRepo(repo));

  QStringList conflicts;
  const QByteArray clean =
      GitIntegration::repositoryFingerprint(repo, &conflicts);
  QVERIFY(!clean.isEmpty());
  QVERIFY(conflicts.isEmpty());
  QCOMPARE(GitIntegration::repositoryFingerprint(repo, nullptr), clean);

  writeFile(repo + "/a.txt", "two\n");
  const QByteArray dirty = GitIntegration::repositoryFingerprint(repo, nullptr);
  QVERIFY(dirty != clean);
  writeFile(repo + "/a.txt", "two, longer\n");
  QVERIFY(GitIntegration::repositoryFingerprint(repo, nullptr) != dirty);

  QVERIFY(gitIn(repo, {"commit", "-am", "second"}));
  const QByteArray committed =
      GitIntegration::repositoryFingerprint(repo, nullptr);
  QVERIFY(committed != clean);

  writeFile(repo + "/a.txt", "stashed\n");
  QVERIFY(gitIn(repo, {"stash"}));
  QVERIFY(GitIntegration::repositoryFingerprint(repo, nullptr) != committed);
  QVERIFY(gitIn(repo, {"stash", "drop"}));

  QVERIFY(gitIn(repo, {"checkout", "-b", "other", "HEAD~1"}));
  writeFile(repo + "/a.txt", "other\n");
  QVERIFY(gitIn(repo, {"commit", "-am", "other"}));
  QVERIFY(gitIn(repo, {"checkout", "main"}));
  QVERIFY(!gitIn(repo, {"merge", "other"}));

  conflicts.clear();
  QVERIFY(!GitIntegration::repositoryFingerprint(repo, &conflicts).isEmpty());
  QCOMPARE(conflicts, QStringList{"a.txt"});

  QVERIFY(
      GitIntegration::repositoryFingerprint(dir.path() + "/missing", nullptr)
          .isEmpty());
}

void TestGitIntegration::testExternalChangesDetected() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString repo = dir.path() + "/poll_repo";
  QVERIFY(initSeededRepo(repo));
  QVERIFY(gitIn(repo, {"checkout", "-b", "other"}));
  writeFile(repo + "/a.txt", "other\n");
  QVERIFY(gitIn(repo, {"commit", "-am", "other"}));
  QVERIFY(gitIn(repo, {"checkout", "main"}));

  GitIntegration git;
  git.setAutoRefreshInterval(0);
  QCOMPARE(git.autoRefreshInterval(), 0);
  QVERIFY(git.setRepositoryPath(repo));
  QSignalSpy external(&git, &GitIntegration::externalChangesDetected);
  QSignalSpy status(&git, &GitIntegration::statusChanged);
  QSignalSpy conflicts(&git, &GitIntegration::mergeConflictsDetected);
  QTest::qWait(500);

  git.checkForExternalChanges();
  QTest::qWait(500);
  QCOMPARE(external.count(), 0);

  writeFile(repo + "/b.txt", "new\n");
  QVERIFY(gitIn(repo, {"add", "b.txt"}));
  QVERIFY(gitIn(repo, {"commit", "-m", "external"}));
  git.checkForExternalChanges();
  QTRY_COMPARE_WITH_TIMEOUT(external.count(), 1, 5000);
  QVERIFY(status.count() >= 1);
  git.checkForExternalChanges();
  QTest::qWait(500);
  QCOMPARE(external.count(), 1);

  writeFile(repo + "/c.txt", "mine\n");
  QVERIFY(git.stageFile("c.txt"));
  QTest::qWait(800);
  git.checkForExternalChanges();
  QTest::qWait(500);
  QCOMPARE(external.count(), 1);

  bool open = false;
  git.setAutoRefreshGate([&open]() { return open; });
  writeFile(repo + "/a.txt", "main\n");
  QVERIFY(gitIn(repo, {"commit", "-am", "external two"}));
  git.checkForExternalChanges();
  QTest::qWait(800);
  QCOMPARE(external.count(), 1);
  open = true;
  git.checkForExternalChanges();
  QTRY_COMPARE_WITH_TIMEOUT(external.count(), 2, 5000);

  QVERIFY(!gitIn(repo, {"merge", "other"}));
  git.checkForExternalChanges();
  QTRY_COMPARE_WITH_TIMEOUT(external.count(), 3, 5000);
  QCOMPARE(conflicts.count(), 1);
  QCOMPARE(conflicts.first().first().toStringList(), QStringList{"a.txt"});

  writeFile(repo + "/a.txt", "resolved\n");
  QVERIFY(gitIn(repo, {"commit", "-am", "merge"}));
  git.checkForExternalChanges();
  QTRY_COMPARE_WITH_TIMEOUT(external.count(), 4, 5000);
  QVERIFY(!git.hasMergeConflicts());
}

QString TestGitIntegration::makeRepo(const QString &name) {
  const QString path = m_tempDir.path() + "/" + name;
  if (!QDir().mkpath(path) || !runGitCommandAt(path, {"init", "-q"}) ||
      !runGitCommandAt(path, {"config", "user.email", "test@test.com"}) ||
      !runGitCommandAt(path, {"config", "user.name", "Test User"})) {
    return QString();
  }
  return path;
}

QString TestGitIntegration::gitOutputAt(const QString &path,
                                        const QStringList &args) {
  QProcess process;
  process.setWorkingDirectory(path);
  process.start("git", args);
  process.waitForFinished(GIT_COMMAND_TIMEOUT_MS);
  return QString::fromUtf8(process.readAllStandardOutput());
}

QString TestGitIntegration::commitFileAt(const QString &path,
                                         const QString &fileName,
                                         const QString &content,
                                         const QString &message) {
  QFile file(path + "/" + fileName);
  if (!file.open(QIODevice::WriteOnly)) {
    return QString();
  }
  file.write(content.toUtf8());
  file.close();
  if (!runGitCommandAt(path, {"add", "--", fileName}) ||
      !runGitCommandAt(path, {"commit", "-q", "-m", message})) {
    return QString();
  }
  return gitOutputAt(path, {"rev-parse", "HEAD"}).trimmed();
}

static QString readFileAt(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return QString();
  }
  return QString::fromUtf8(file.readAll());
}

static void writeFileAt(const QString &path, const QString &content) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(content.toUtf8());
}

void TestGitIntegration::testDropHeadKeepsUncommittedWork() {
  const QString repo = makeRepo("drop-head-dirty");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "a.txt", "a\n", "one").isEmpty());
  const QString head = commitFileAt(repo, "b.txt", "b\n", "two");
  QVERIFY(!head.isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));

  writeFileAt(repo + "/b.txt", "b edited\n");
  QVERIFY(!git.dropCommit(head));
  QCOMPARE(readFileAt(repo + "/b.txt"), QString("b edited\n"));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed(), head);

  QVERIFY(runGitCommandAt(repo, {"checkout", "--", "b.txt"}));
  writeFileAt(repo + "/a.txt", "a edited\n");
  QVERIFY(git.dropCommit(head));
  QCOMPARE(readFileAt(repo + "/a.txt"), QString("a edited\n"));
  QCOMPARE(gitOutputAt(repo, {"log", "-1", "--format=%s"}).trimmed(),
           QString("one"));
}

void TestGitIntegration::testDropOlderCommitInPathWithSpaces() {
  const QString repo = makeRepo("repo with spaces $(touch injected)");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "a.txt", "a\n", "one").isEmpty());
  const QString middle = commitFileAt(repo, "b.txt", "b\n", "two");
  QVERIFY(!commitFileAt(repo, "c.txt", "c\n", "three").isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  QVERIFY(git.dropCommit(middle));

  QCOMPARE(gitOutputAt(repo, {"log", "--format=%s"}).trimmed(),
           QString("three\none"));
  QVERIFY(!QFileInfo::exists(repo + "/b.txt"));
  QVERIFY(QFileInfo::exists(repo + "/c.txt"));
  QVERIFY(!QFileInfo::exists(repo + "/injected"));
  QVERIFY(!QFileInfo::exists(m_tempDir.path() + "/injected"));
  QVERIFY(!git.isRebaseInProgress());
}

void TestGitIntegration::testDropCommitRefusesCommitOffBranch() {
  const QString repo = makeRepo("drop-foreign");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "a.txt", "a\n", "one").isEmpty());
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-b", "other"}));
  const QString foreign = commitFileAt(repo, "f.txt", "f\n", "foreign");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-"}));
  const QString head = commitFileAt(repo, "b.txt", "b\n", "two");

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  QVERIFY(!git.dropCommit(foreign));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed(), head);
  QVERIFY(!git.moveCommitToBranch(foreign, "other"));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed(), head);
}

void TestGitIntegration::testSquashRequiresRunEndingAtHead() {
  const QString repo = makeRepo("squash-range");
  QVERIFY(!repo.isEmpty());
  const QString c1 = commitFileAt(repo, "a.txt", "1\n", "c1");
  const QString c2 = commitFileAt(repo, "a.txt", "2\n", "c2");
  const QString c3 = commitFileAt(repo, "a.txt", "3\n", "c3");
  const QString c4 = commitFileAt(repo, "a.txt", "4\n", "c4");
  QVERIFY(!c4.isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));

  QVERIFY(!git.squashCommits({c2, c3}, "middle"));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed(), c4);

  writeFileAt(repo + "/staged.txt", "staged\n");
  QVERIFY(runGitCommandAt(repo, {"add", "staged.txt"}));

  QVERIFY(git.squashCommits({c4, c3}, "c3+c4"));
  QCOMPARE(gitOutputAt(repo, {"log", "--format=%s"}).trimmed(),
           QString("c3+c4\nc2\nc1"));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD~1"}).trimmed(), c2);
  QCOMPARE(gitOutputAt(repo, {"show", "HEAD:a.txt"}), QString("4\n"));
  QCOMPARE(gitOutputAt(repo, {"diff", "--cached", "--name-only"}).trimmed(),
           QString("staged.txt"));

  const QString newHead = gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed();
  QVERIFY(git.squashCommits({c1, c2, newHead}, "everything"));
  QCOMPARE(gitOutputAt(repo, {"rev-list", "--count", "HEAD"}).trimmed(),
           QString("1"));
  QCOMPARE(gitOutputAt(repo, {"show", "HEAD:a.txt"}), QString("4\n"));
}

void TestGitIntegration::testMoveCommitRefusesDetachedHead() {
  const QString repo = makeRepo("move-detached");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "a.txt", "a\n", "one").isEmpty());
  QVERIFY(runGitCommandAt(repo, {"branch", "target"}));
  const QString head = commitFileAt(repo, "b.txt", "b\n", "two");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "--detach"}));

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  const QString targetTip =
      gitOutputAt(repo, {"rev-parse", "target"}).trimmed();
  QVERIFY(!git.moveCommitToBranch(head, "target"));
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "target"}).trimmed(), targetTip);
  QCOMPARE(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed(), head);
}

void TestGitIntegration::testStatusAndConflictsWithUnusualPaths() {
  const QString repo = makeRepo("unusual-paths");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "old name.txt", "same\n", "base").isEmpty());
  QVERIFY(!commitFileAt(repo, "c d.txt", "base\n", "conflict base").isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));

  QVERIFY(runGitCommandAt(repo, {"mv", "old name.txt", "new name.txt"}));
  writeFileAt(repo + QString::fromUtf8("/caf\xc3\xa9 -> x.txt"), "u\n");

  const QList<GitFileInfo> status = git.getStatus();
  QCOMPARE(status.size(), 2);
  bool sawRename = false;
  bool sawUnicode = false;
  for (const GitFileInfo &info : status) {
    if (info.indexStatus == GitFileStatus::Renamed) {
      sawRename = true;
      QCOMPARE(info.filePath, QString("new name.txt"));
      QCOMPARE(info.originalPath, QString("old name.txt"));
    } else {
      sawUnicode = true;
      QCOMPARE(info.filePath, QString::fromUtf8("caf\xc3\xa9 -> x.txt"));
      QCOMPARE(info.workTreeStatus, GitFileStatus::Untracked);
    }
  }
  QVERIFY(sawRename && sawUnicode);

  QVERIFY(runGitCommandAt(repo, {"commit", "-q", "-m", "rename"}));
  QVERIFY(QFile::remove(repo + QString::fromUtf8("/caf\xc3\xa9 -> x.txt")));
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-b", "side"}));
  QVERIFY(!commitFileAt(repo, "c d.txt", "side\n", "side").isEmpty());
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-"}));
  QVERIFY(!commitFileAt(repo, "c d.txt", "main\n", "main").isEmpty());
  QVERIFY(!runGitCommandAt(repo, {"merge", "side"}));

  QCOMPARE(git.getConflictedFiles(), QStringList{"c d.txt"});
  const QList<QPair<QString, QString>> unmerged = git.unmergedEntries();
  QCOMPARE(unmerged.size(), 1);
  QCOMPARE(unmerged.first().first, QString("c d.txt"));
  QCOMPARE(unmerged.first().second, QString("UU"));
  QVERIFY(git.isMergeInProgress());
}

void TestGitIntegration::testMergeInProgressInLinkedWorktree() {
  const QString repo = makeRepo("worktree-main");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "f.txt", "base\n", "base").isEmpty());
  const QString mainBranch =
      gitOutputAt(repo, {"symbolic-ref", "--short", "HEAD"}).trimmed();
  QVERIFY(runGitCommandAt(repo, {"branch", "side"}));
  QVERIFY(!commitFileAt(repo, "f.txt", "main\n", "main").isEmpty());

  const QString linked = m_tempDir.path() + "/worktree-linked";
  QVERIFY(runGitCommandAt(repo, {"worktree", "add", "-q", linked, "side"}));
  QVERIFY(!commitFileAt(linked, "f.txt", "side\n", "side").isEmpty());
  QVERIFY(!runGitCommandAt(linked, {"merge", mainBranch}));

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(linked));
  QVERIFY(git.isMergeInProgress());
}

void TestGitIntegration::testDiffKeepsTrailingWhitespace() {
  const QString repo = makeRepo("trailing-ws");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "t.txt", "one\n", "base").isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));

  writeFileAt(repo + "/t.txt", "one\ntwo  \n");
  const QString diff = git.getFileDiff("t.txt", false);
  QVERIFY2(diff.endsWith("+two  \n"), qPrintable(diff));
  QVERIFY(git.getWorkingVsHeadDiff("t.txt").endsWith("+two  \n"));

  QVERIFY(git.stageHunkAtLine(repo + "/t.txt", 2));
  QCOMPARE(gitOutputAt(repo, {"show", ":t.txt"}), QString("one\ntwo  \n"));
}

void TestGitIntegration::testRestoreFileFromHead() {
  const QString repo = makeRepo("restore-head");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "r.txt", "committed\n", "base").isEmpty());

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));

  writeFileAt(repo + "/r.txt", "staged\n");
  QVERIFY(runGitCommandAt(repo, {"add", "r.txt"}));
  writeFileAt(repo + "/r.txt", "unstaged\n");

  QVERIFY(git.restoreFileFromHead("r.txt"));
  QCOMPARE(readFileAt(repo + "/r.txt"), QString("committed\n"));
  QVERIFY(gitOutputAt(repo, {"status", "--porcelain"}).trimmed().isEmpty());
}

void TestGitIntegration::testBranchesIgnoreDetachedHead() {
  const QString upstream = makeRepo("branches-upstream");
  QVERIFY(!upstream.isEmpty());
  QVERIFY(!commitFileAt(upstream, "a.txt", "a\n", "one").isEmpty());
  QVERIFY(!commitFileAt(upstream, "b.txt", "b\n", "two").isEmpty());

  const QString clone = m_tempDir.path() + "/branches-clone";
  QVERIFY(runGitCommandAt(m_tempDir.path(), {"clone", "-q", upstream, clone}));
  QVERIFY(runGitCommandAt(clone, {"branch", "origin/lookalike"}));
  QVERIFY(runGitCommandAt(clone, {"checkout", "-q", "--detach", "HEAD~1"}));

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(clone));

  bool sawLookalike = false;
  bool sawRemote = false;
  for (const GitBranchInfo &branch : git.getBranches()) {
    QVERIFY2(!branch.name.contains("detached"), qPrintable(branch.name));
    QVERIFY(!branch.isCurrent);
    QVERIFY(branch.name != "origin/HEAD");
    if (branch.name == "origin/lookalike") {
      sawLookalike = true;
      QVERIFY(!branch.isRemote);
    }
    if (branch.isRemote) {
      sawRemote = true;
      QVERIFY(branch.name.startsWith("origin/"));
    }
  }
  QVERIFY(sawLookalike);
  QVERIFY(sawRemote);
}

void TestGitIntegration::testCommitFileStatsWithRename() {
  const QString repo = makeRepo("numstat-rename");
  QVERIFY(!repo.isEmpty());
  QVERIFY(!commitFileAt(repo, "old name.txt", "l1\nl2\nl3\nl4\n", "base")
               .isEmpty());
  QVERIFY(runGitCommandAt(repo, {"mv", "old name.txt", "new name.txt"}));
  QVERIFY(runGitCommandAt(repo, {"commit", "-q", "-m", "rename"}));

  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  const QList<GitCommitFileStat> stats = git.getCommitFileStats("HEAD");
  QCOMPARE(stats.size(), 1);
  QCOMPARE(stats.first().filePath, QString("new name.txt"));
}

void TestGitIntegration::testBlameSummaryReportsNewestCommit() {
  const auto line = [](const QString &hash, const QString &author,
                       const QString &date, const QString &age) {
    GitBlameLineInfo info;
    info.commitHash = hash;
    info.author = author;
    info.date = date;
    info.relativeDate = age;
    return info;
  };
  const GitBlameLineInfo older =
      line("a1", "Zed", "2026-01-01T10:00:00", "11 months ago");
  const GitBlameLineInfo newer =
      line("b2", "Amy", "2026-11-30T10:00:00", "4 days ago");
  const GitBlameLineInfo uncommitted = line(
      QString(40, '0'), "Not Committed Yet", "2026-12-04T10:00:00", "just now");

  QCOMPARE(GitIntegration::summarizeBlame({older, newer, uncommitted}),
           QString("2 authors (Amy, Zed) | 4 days ago"));
  QCOMPARE(GitIntegration::summarizeBlame({older}),
           QString("1 author (Zed) | 11 months ago"));
  QVERIFY(GitIntegration::summarizeBlame({uncommitted}).isEmpty());
  // The fallback format only knows the day.
  QCOMPARE(
      GitIntegration::summarizeBlame({line("a1", "Zed", {}, "2025-02-01"),
                                      line("b2", "Zed", {}, "2026-02-01")}),
      QString("1 author (Zed) | 2026-02-01"));
}

void TestGitIntegration::testRewordOlderCommit() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));
  const auto run = [this](const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(m_repoPath);
    process.start("git", args);
    process.waitForFinished();
    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  };
  for (const QString name : {"r1", "r2", "r3"}) {
    QFile file(m_repoPath + "/" + name);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("x");
    file.close();
    run({"add", name});
    run({"commit", "-m", name});
  }
  QVERIFY(git.rewordCommit(run({"rev-parse", "HEAD~1"}), "better\n\nwhy"));
  QCOMPARE(run({"log", "-3", "--format=%s"}), QString("r3\nbetter\nr1"));
  QCOMPARE(run({"log", "-1", "--skip=1", "--format=%b"}), QString("why"));
}

void TestGitIntegration::testErrorsSayWhy() {
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(m_repoPath));
  QSignalSpy errors(&git, &GitIntegration::errorOccurred);
  QVERIFY(!git.checkoutBranch("no-such-branch"));
  QCOMPARE(errors.count(), 1);
  const QString message = errors.first().first().toString();
  QVERIFY2(message.contains("invalid reference"), qPrintable(message));
}

void TestGitIntegration::testRewordKeepsLinesWithHashes() {
  const QString repo = makeRepo("reword-hash");
  commitFileAt(repo, "a.txt", "1\n", "one");
  const QString middle = commitFileAt(repo, "b.txt", "2\n", "two");
  commitFileAt(repo, "c.txt", "3\n", "three");
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  QVERIFY(git.rewordCommit(middle, "#42 fix the lock\n\n# Why\n;)"));
  QCOMPARE(
      gitOutputAt(repo, {"log", "-1", "--skip=1", "--format=%B"}).trimmed(),
      QString("#42 fix the lock\n\n# Why\n;)"));
}

void TestGitIntegration::testRewritingLeavesAnOpenRebaseAlone() {
  const QString repo = makeRepo("open-rebase");
  commitFileAt(repo, "a.txt", "base\n", "one");
  const QString middle = commitFileAt(repo, "b.txt", "2\n", "two");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-b", "side", "HEAD~1"}));
  commitFileAt(repo, "a.txt", "side\n", "side");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-"}));
  commitFileAt(repo, "c.txt", "3\n", "three");
  commitFileAt(repo, "a.txt", "main\n", "four");
  runGitCommandAt(repo, {"rebase", "side"});
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  QVERIFY(git.isRebaseInProgress());
  writeFileAt(repo + "/a.txt", "resolved\n");
  const QString replayed = gitOutputAt(repo, {"rev-parse", "HEAD~1"}).trimmed();

  QSignalSpy errors(&git, &GitIntegration::errorOccurred);
  QVERIFY(!git.rewordCommit(replayed, "new"));
  QVERIFY(!git.dropCommit(replayed));
  QVERIFY(!git.dropCommit(gitOutputAt(repo, {"rev-parse", "HEAD"}).trimmed()));
  QCOMPARE(errors.count(), 3);
  QVERIFY2(errors.first().first().toString().contains("in progress"),
           qPrintable(errors.first().first().toString()));
  QVERIFY(git.isRebaseInProgress());
  QCOMPARE(readFileAt(repo + "/a.txt"), QString("resolved\n"));
  Q_UNUSED(middle)
}

void TestGitIntegration::testFailedMergeSaysWhy() {
  const QString repo = makeRepo("merge-why");
  commitFileAt(repo, "a.txt", "1\n", "one");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-b", "side"}));
  commitFileAt(repo, "a.txt", "2\n", "two");
  QVERIFY(runGitCommandAt(repo, {"checkout", "-q", "-"}));
  writeFileAt(repo + "/a.txt", "unsaved work\n");
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  QSignalSpy errors(&git, &GitIntegration::errorOccurred);
  QVERIFY(!git.mergeBranch("side"));
  QVERIFY(!errors.isEmpty());
  const QString message = errors.last().first().toString();
  QVERIFY2(message.contains("a.txt"), qPrintable(message));
}

void TestGitIntegration::testPatchesHaveContextWhateverTheConfiguration() {
  const QString repo = makeRepo("no-context");
  commitFileAt(repo, "a.txt", "1\n2\n3\n4\n5\n", "one");
  QVERIFY(runGitCommandAt(repo, {"config", "diff.context", "0"}));
  writeFileAt(repo + "/a.txt", "1\n2\n4\n5\n");
  GitIntegration git;
  QVERIFY(git.setRepositoryPath(repo));
  const QString patch = git.getFileDiff("a.txt");
  QVERIFY2(patch.contains("\n 2\n-3\n 4\n"), qPrintable(patch));
  QVERIFY(git.applyPatch(patch, false, true));
  QCOMPARE(readFileAt(repo + "/a.txt"), QString("1\n2\n3\n4\n5\n"));
}

QTEST_MAIN(TestGitIntegration)
#include "test_gitintegration.moc"
