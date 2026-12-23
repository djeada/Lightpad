#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

#include "filetree/filedirtreemodel.h"

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

class TestFileDirTreeModel : public QObject {
  Q_OBJECT

private slots:
  void testCopyKeepsLinksInsideTheFolder();
  void init();

  void testCreateFileWithNestedPath();
  void testCreateRejectsExistingName();
  void testCreateFolderReportsItsPath();
  void testCopyKeepsHiddenFiles();
  void testRemoveDeletesHiddenFiles();
  void testRemoveDoesNotFollowSymlinks();
  void testCopyRecreatesSymlinkRatherThanFollowingIt();
  void testIsInsideComparesWholeComponents();
  void testMoveRefusesToNestFolderInItself();
  void testMoveIntoAnotherFolder();
  void testMoveIntoSameFolderIsANoOp();
  void testCopyIntoAddsSuffixOnCollision();
  void testDuplicateWorksForDirectories();
  void testClipboardRoundTripCopy();
  void testClipboardRoundTripCut();
  void testRenameAndMoveReportMovedPaths();
  void testIsInsideSeesThroughSymlinks();
  void testCreateRejectsEscapingNames();
  void testNestedSelectionsAreOperatedOnOnce();
  void testFailedCutItemsStayOnClipboard();
  void testInvalidDestinationsLeaveSourcesIntact();
  void testCreateRejectsEscapingSymlink();
  void testDanglingSymlinkIsACollision();
  void testDuplicatePreservesFileSymlinks();
  void testDotfileAndDottedFolderSuffixes();
  void testFailedCopyRollsBackPartialDirectory();

private:
  QString path(const QString &relative) const;
  QString makeFile(const QString &relative, const QString &contents = "x");
  QString makeDir(const QString &relative);

  QTemporaryDir m_tempDir;
};

QString TestFileDirTreeModel::path(const QString &relative) const {
  return m_tempDir.path() + "/" + relative;
}

QString TestFileDirTreeModel::makeFile(const QString &relative,
                                       const QString &contents) {
  const QString absolute = path(relative);
  QDir().mkpath(QFileInfo(absolute).absolutePath());
  QFile file(absolute);
  if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    file.write(contents.toUtf8());
    file.close();
  }
  return absolute;
}

QString TestFileDirTreeModel::makeDir(const QString &relative) {
  const QString absolute = path(relative);
  QDir().mkpath(absolute);
  return absolute;
}

void TestFileDirTreeModel::init() { QVERIFY(m_tempDir.isValid()); }

void TestFileDirTreeModel::testCreateFileWithNestedPath() {
  FileDirTreeModel model;
  const QString root = makeDir("nested-root");

  QString created;
  QVERIFY(model.createNewFile(root, "ui/widgets/panel.cpp", &created));

  QCOMPARE(created, root + "/ui/widgets/panel.cpp");
  QVERIFY(QFileInfo::exists(created));
}

void TestFileDirTreeModel::testCreateRejectsExistingName() {
  FileDirTreeModel model;
  const QString root = makeDir("existing-root");
  makeFile("existing-root/taken.txt");

  QSignalSpy errors(&model, &FileDirTreeModel::errorOccurred);
  QVERIFY(!model.createNewFile(root, "taken.txt"));
  QCOMPARE(errors.count(), 1);
  QVERIFY(errors.first().first().toString().contains("taken.txt"));
}

void TestFileDirTreeModel::testCreateFolderReportsItsPath() {
  FileDirTreeModel model;
  const QString root = makeDir("folder-root");

  QString created;
  QVERIFY(model.createNewDirectory(root, "assets", &created));
  QCOMPARE(created, root + "/assets");
  QVERIFY(QFileInfo(created).isDir());
}

void TestFileDirTreeModel::testCopyKeepsHiddenFiles() {
  FileDirTreeModel model;
  makeDir("hidden-src");
  makeFile("hidden-src/.gitignore", "build/\n");
  makeFile("hidden-src/visible.txt");
  const QString destination = makeDir("hidden-dest");

  QString created;
  QVERIFY(model.copyInto(path("hidden-src"), destination, &created));

  QVERIFY(QFileInfo::exists(created + "/.gitignore"));
  QVERIFY(QFileInfo::exists(created + "/visible.txt"));
}

void TestFileDirTreeModel::testRemoveDeletesHiddenFiles() {
  FileDirTreeModel model;
  const QString target = makeDir("remove-me");
  makeFile("remove-me/.hidden", "secret");

  QVERIFY(model.removeFileOrDirectory(target, DeleteMode::Permanent));
  QVERIFY(!QFileInfo::exists(target));
}

void TestFileDirTreeModel::testRemoveDoesNotFollowSymlinks() {
#ifdef Q_OS_WIN
  QSKIP("Symlink creation needs elevation on Windows");
#endif
  FileDirTreeModel model;
  const QString outside = makeDir("outside-tree");
  const QString treasure = makeFile("outside-tree/treasure.txt", "keep me");
  const QString container = makeDir("link-container");
  QVERIFY(QFile::link(outside, container + "/link-to-outside"));

  QVERIFY(model.removeFileOrDirectory(container, DeleteMode::Permanent));

  QVERIFY(!QFileInfo::exists(container));

  QVERIFY(QFileInfo::exists(treasure));
}

void TestFileDirTreeModel::testCopyRecreatesSymlinkRatherThanFollowingIt() {
#ifdef Q_OS_WIN
  QSKIP("Symlink creation needs elevation on Windows");
#endif
  FileDirTreeModel model;
  const QString outside = makeDir("copy-outside");
  makeFile("copy-outside/big.bin", "lots of data");
  const QString source = makeDir("copy-src");
  QVERIFY(QFile::link(outside, source + "/link"));
  const QString destination = makeDir("copy-dest");

  QString created;
  QVERIFY(model.copyInto(source, destination, &created));

  const QFileInfo copiedLink(created + "/link");
  QVERIFY(copiedLink.isSymLink());
  QVERIFY(!QFileInfo::exists(created + "/link/big.bin") ||
          copiedLink.isSymLink());
}

void TestFileDirTreeModel::testIsInsideComparesWholeComponents() {
  QVERIFY(FileDirTreeModel::isInside("/a/b", "/a/b"));
  QVERIFY(FileDirTreeModel::isInside("/a/b", "/a/b/c"));

  QVERIFY(!FileDirTreeModel::isInside("/a/b", "/a/bc"));
  QVERIFY(!FileDirTreeModel::isInside("/a/b", "/a"));
}

void TestFileDirTreeModel::testMoveRefusesToNestFolderInItself() {
  FileDirTreeModel model;
  const QString outer = makeDir("outer");
  const QString inner = makeDir("outer/inner");

  QSignalSpy errors(&model, &FileDirTreeModel::errorOccurred);
  QVERIFY(!model.moveInto(outer, inner));
  QCOMPARE(errors.count(), 1);
  QVERIFY(QFileInfo(outer).isDir());
  QVERIFY(QFileInfo(inner).isDir());
}

void TestFileDirTreeModel::testMoveIntoAnotherFolder() {
  FileDirTreeModel model;
  const QString source = makeFile("move-src/note.txt", "content");
  const QString destination = makeDir("move-dest");

  QString created;
  QVERIFY(model.moveInto(source, destination, &created));

  QCOMPARE(created, destination + "/note.txt");
  QVERIFY(QFileInfo::exists(created));
  QVERIFY(!QFileInfo::exists(source));
}

void TestFileDirTreeModel::testMoveIntoSameFolderIsANoOp() {
  FileDirTreeModel model;
  const QString source = makeFile("same-folder/note.txt");

  QSignalSpy errors(&model, &FileDirTreeModel::errorOccurred);
  QString created;
  QVERIFY(model.moveInto(source, path("same-folder"), &created));

  QCOMPARE(created, source);
  QCOMPARE(errors.count(), 0);
  QVERIFY(!QFileInfo::exists(path("same-folder/note (1).txt")));
}

void TestFileDirTreeModel::testCopyIntoAddsSuffixOnCollision() {
  FileDirTreeModel model;
  const QString source = makeFile("collide-src/note.txt", "a");
  const QString destination = makeDir("collide-dest");
  makeFile("collide-dest/note.txt", "b");

  QString created;
  QVERIFY(model.copyInto(source, destination, &created));

  QCOMPARE(created, destination + "/note (1).txt");
  QVERIFY(QFileInfo::exists(destination + "/note.txt"));
}

void TestFileDirTreeModel::testDuplicateWorksForDirectories() {
  FileDirTreeModel model;
  const QString source = makeDir("dup-src");
  makeFile("dup-src/inner.txt");

  QString created;
  QVERIFY(model.duplicateEntry(source, &created));

  QVERIFY(QFileInfo(created).isDir());
  QVERIFY(QFileInfo::exists(created + "/inner.txt"));
}

void TestFileDirTreeModel::testClipboardRoundTripCopy() {
  FileDirTreeModel model;
  const QString source = makeFile("clip-copy/note.txt", "payload");
  const QString destination = makeDir("clip-copy-dest");

  QVERIFY(model.copyToClipboard(QStringList{source}));
  QVERIFY(model.canPaste());

  QStringList created;
  QVERIFY(model.pasteFromClipboard(destination, &created));

  QCOMPARE(created.size(), 1);
  QVERIFY(QFileInfo::exists(destination + "/note.txt"));

  QVERIFY(QFileInfo::exists(source));
}

void TestFileDirTreeModel::testClipboardRoundTripCut() {
  FileDirTreeModel model;
  const QString source = makeFile("clip-cut/note.txt", "payload");
  const QString destination = makeDir("clip-cut-dest");

  QVERIFY(model.cutToClipboard(QStringList{source}));

  QStringList created;
  QVERIFY(model.pasteFromClipboard(destination, &created));

  QVERIFY(QFileInfo::exists(destination + "/note.txt"));
  QVERIFY(!QFileInfo::exists(source));

  QVERIFY(!model.canPaste());
}

void TestFileDirTreeModel::testRenameAndMoveReportMovedPaths() {
  FileDirTreeModel model;
  QSignalSpy spy(&model, &FileDirTreeModel::pathMoved);

  const QString file = makeFile("src/a.txt");
  const QString renamed = path("src/b.txt");
  QVERIFY(model.renameFileOrDirectory(file, renamed));
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), QFileInfo(file).absoluteFilePath());
  QCOMPARE(spy.at(0).at(1).toString(), QFileInfo(renamed).absoluteFilePath());

  const QString dest = makeDir("dest");
  QString created;
  QVERIFY(model.moveInto(path("src"), dest, &created));
  QCOMPARE(spy.count(), 2);
  QCOMPARE(spy.at(1).at(0).toString(),
           QFileInfo(path("src")).absoluteFilePath());
  QCOMPARE(spy.at(1).at(1).toString(), QFileInfo(created).absoluteFilePath());
}

void TestFileDirTreeModel::testIsInsideSeesThroughSymlinks() {
  const QString folder = makeDir("real");
  const QString link = path("link");
  QVERIFY(QFile::link(folder, link));

  QVERIFY(FileDirTreeModel::isInside(folder, link + "/new-child"));
  QVERIFY(FileDirTreeModel::isInside(folder, link));

  FileDirTreeModel model;
  QVERIFY(!model.copyInto(folder, link));
  QVERIFY(!QFileInfo::exists(folder + "/real"));
}

void TestFileDirTreeModel::testCreateRejectsEscapingNames() {
  FileDirTreeModel model;
  const QString dir = makeDir("box");
  QVERIFY(!model.createNewFile(dir, "../escaped.txt"));
  QVERIFY(!QFileInfo::exists(path("escaped.txt")));
  QVERIFY(!model.createNewDirectory(dir, "a/../../out"));
  QVERIFY(!QFileInfo::exists(path("out")));
  QVERIFY(model.createNewFile(dir, "nested/ok.txt"));
}

void TestFileDirTreeModel::testNestedSelectionsAreOperatedOnOnce() {
  FileDirTreeModel model;
  const QString parent = makeDir("selection-parent");
  const QString child = makeFile("selection-parent/note.txt");
  const QString destination = makeDir("selection-dest");
  QCOMPARE(FileDirTreeModel::topLevelPaths({child, parent, child}),
           QStringList{parent});
  QVERIFY(model.copyToClipboard({child, parent, parent}));
  QStringList created;
  QVERIFY(model.pasteFromClipboard(destination, &created));
  QCOMPARE(created.size(), 1);
  QVERIFY(QFileInfo::exists(created.first() + "/note.txt"));
  QVERIFY(!QFileInfo::exists(destination + "/note.txt"));
}

void TestFileDirTreeModel::testFailedCutItemsStayOnClipboard() {
  FileDirTreeModel model;
  const QString source = makeFile("partial-cut/source.txt", "keep me");
  const QString missing = path("partial-cut/missing.txt");
  const QString destination = makeDir("partial-cut-dest");
  QVERIFY(model.cutToClipboard({source, missing}));
  QStringList created;
  QVERIFY(model.pasteFromClipboard(destination, &created));
  QCOMPARE(created.size(), 1);
  QVERIFY(!QFileInfo::exists(source));
  QVERIFY(model.canPaste());
  const auto *mime = QGuiApplication::clipboard()->mimeData();
  QCOMPARE(mime->urls().size(), 1);
  QCOMPARE(mime->urls().first().toLocalFile(), missing);
  QVERIFY(mime->data("x-special/gnome-copied-files").startsWith("cut\n"));

  makeFile("partial-cut/missing.txt", "recovered");
  QVERIFY(model.pasteFromClipboard(destination));
  QVERIFY(!QFileInfo::exists(missing));
  QVERIFY(!model.canPaste());
}

void TestFileDirTreeModel::testInvalidDestinationsLeaveSourcesIntact() {
  FileDirTreeModel model;
  const QString source = makeFile("bad-dest-source.txt", "original");
  const QString notDirectory = makeFile("not-a-directory", "do not replace");
  QVERIFY(!model.copyInto(source, notDirectory));
  QVERIFY(!model.moveInto(source, path("missing-destination")));
  QVERIFY(QFileInfo::exists(source));
  QVERIFY(!model.createNewFile(path("missing-parent"), "file.txt"));
}

void TestFileDirTreeModel::testCreateRejectsEscapingSymlink() {
#ifdef Q_OS_WIN
  QSKIP("Creating symlinks may require elevation");
#endif
  FileDirTreeModel model;
  const QString root = makeDir("creation-root");
  const QString outside = makeDir("creation-outside");
  QVERIFY(QFile::link(outside, root + "/escape"));
  QVERIFY(!model.createNewFile(root, "escape/new.txt"));
  QVERIFY(!model.createNewDirectory(root, "escape/new-folder"));
  QVERIFY(!QFileInfo::exists(outside + "/new.txt"));
  QVERIFY(!QFileInfo::exists(outside + "/new-folder"));
}

void TestFileDirTreeModel::testDanglingSymlinkIsACollision() {
#ifdef Q_OS_WIN
  QSKIP("Creating symlinks may require elevation");
#endif
  FileDirTreeModel model;
  const QString root = makeDir("dangling-collision");
  const QString target = makeFile("dangling-target");
  QVERIFY(QFile::link(target, root + "/note.txt"));
  QVERIFY(QFile::remove(target));
  QVERIFY(!model.createNewFile(root, "note.txt"));
  const QString source = makeFile("dangling-src/note.txt", "safe");
  QString created;
  QVERIFY(model.copyInto(source, root, &created));
  QVERIFY(QFileInfo(root + "/note.txt").isSymLink());
  QCOMPARE(QFileInfo(created).fileName(), "note (1).txt");
}

void TestFileDirTreeModel::testDuplicatePreservesFileSymlinks() {
#ifdef Q_OS_WIN
  QSKIP("Creating symlinks may require elevation");
#endif
  FileDirTreeModel model;
  const QString target = makeFile("link-file-target.txt", "original");
  const QString link = path("link-file.txt");
  QVERIFY(QFile::link(target, link));
  QString duplicate;
  QVERIFY(model.duplicateEntry(link, &duplicate));
  QVERIFY(QFileInfo(duplicate).isSymLink());
  QCOMPARE(QFileInfo(duplicate).symLinkTarget(), target);
}

void TestFileDirTreeModel::testDotfileAndDottedFolderSuffixes() {
  FileDirTreeModel model;
  const QString directory = makeDir("project.v1");
  const QString dotfile = makeFile(".env.local");
  QCOMPARE(model.addUniqueSuffix(directory), path("project.v1 (1)"));
  QCOMPARE(model.addUniqueSuffix(dotfile), path(".env.local (1)"));
}

void TestFileDirTreeModel::testFailedCopyRollsBackPartialDirectory() {
#ifdef Q_OS_WIN
  QSKIP("Named pipes are a Unix fixture");
#else
  FileDirTreeModel model;
  const QString source = makeDir("rollback-source");
  makeFile("rollback-source/a-first.txt", "must survive");
  const QByteArray fifo = QFile::encodeName(source + "/z-pipe");
  if (::mkfifo(fifo.constData(), 0600) != 0) {
    QSKIP("This environment cannot create named pipes");
  }
  const QString destination = makeDir("rollback-destination");
  QVERIFY(!model.copyInto(source, destination));
  QVERIFY(QDir(destination)
              .entryList(QDir::NoDotAndDotDot | QDir::AllEntries)
              .isEmpty());
  QVERIFY(QFileInfo::exists(source + "/a-first.txt"));
#endif
}

void TestFileDirTreeModel::testCopyKeepsLinksInsideTheFolder() {
#ifndef Q_OS_UNIX
  QSKIP("Uses POSIX symbolic links");
#else
  FileDirTreeModel model;
  const QString source = makeDir("lib-src");
  makeFile("lib-src/lib.so.1", "original");
  makeDir("lib-src/sub");
  QVERIFY(::symlink("lib.so.1", qPrintable(source + "/lib.so")) == 0);
  QVERIFY(::symlink("../lib.so.1", qPrintable(source + "/sub/up")) == 0);

  QString created;
  QVERIFY(model.copyInto(source, makeDir("lib-dest"), &created));
  QVERIFY(QDir(source).removeRecursively());

  // The copy stands on its own.
  for (const QString &name :
       {QStringLiteral("/lib.so"), QStringLiteral("/sub/up")}) {
    QFile file(created + name);
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(name));
    QCOMPARE(file.readAll(), QByteArray("original"));
    QVERIFY(QFileInfo(created + name).isSymLink());
  }
#endif
}

QTEST_MAIN(TestFileDirTreeModel)
#include "test_filedirtreemodel.moc"
