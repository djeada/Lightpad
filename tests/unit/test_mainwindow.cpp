#include "completion/completionengine.h"
#include "completion/completionwidget.h"
#include "core/autosavemanager.h"
#include "core/editor/documenttext.h"
#include "core/editor/linenumberarea.h"
#include "core/editor/multicursor.h"
#include "core/lightpadpage.h"
#include "core/lightpadtabwidget.h"
#include "core/textarea.h"
#include "editor/vimmode.h"
#include "git/gitintegration.h"
#include "latex/latexpreviewpanel.h"
#include "settings/settingsmanager.h"
#include "theme/themeengine.h"
#include "ui/dialogs/shortcuts.h"
#include "ui/dialogs/themedmessagebox.h"
#include "ui/dialogs/vimsetupdialog.h"
#include "ui/dockutils.h"
#include "ui/mainwindow.h"
#include "ui/panels/breadcrumbwidget.h"
#include "ui/panels/problemspanel.h"
#include "ui/panels/spliteditorcontainer.h"
#include "ui/panels/vimsession.h"

#include "dap/breakpointmanager.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#ifdef HAVE_PDF_SUPPORT
#include <QPdfPageNavigator>
#include <QPdfView>
#endif
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTreeView>
#include <QTreeWidget>
#include <QtTest>

// What happens to the user's files when the real window opens, saves, renames
// and splits them.
class TestMainWindow : public QObject {
  Q_OBJECT

private slots:
  void testFirstStartUsesTheDefaults();
  void testPreviewOpensBesideSourceControl();
  void testPanelsKeepTheirTabsAndHeight();
  void testDiscardedEditsDoNotMoveBreakpoints();
  void testCuttingWithSeveralCaretsCopiesFirst();
  void testBackPassesPlacesThatAreGone();
  void testLatexBuildPanelOpens();
#ifdef HAVE_PDF_SUPPORT
  void testLatexSyncFromChapterToPdfAndBack();
#endif
  void testVimPreviewCommands();
  void testVimSetupOpensLightpadVimrc();
  void testBracketKeysIndentLines();
  void init();
  void cleanup();

  void testSavingAViewerTabLeavesTheFileAlone();
  void testSmallBinaryPreviewStaysReadOnly();
  void testPreviewTracksChangesAfterClosingFullEditor();
  void testEditingActionsFollowTheSelectedTab();
  void testFailedReadLeavesCurrentTabAlone();
  void testOpeningAFileKeepsEmptyRevisionTabs();
  void testSaveKeepsNoBreakSpaces();
  void testNavigatingDoesNotRewritePythonText();
  void testPythonTabsAfterOrdinaryTyping();
  void testPairingAfterEarlierEdits();
  void testSaveAllWritesDirtyEditorsAcrossGroups();
  void testCancelledSaveStopsLaunch();
#ifndef Q_OS_WIN
  void testOpenInNeovim();
  void testVimSetupPreviewAndSave();
  void testLaunchAfterChangingProject();
#endif
  void testRenameKeepsEncodingAndLineEndings();
  void testSaveAsRetiresOldPath();
  void testSaveCleanupOnlyAppliesAfterSuccess();
  void testClosingWithoutSavingCancelsAutoSave();
  void testUndoInOtherPaneKeepsAutoSavePending();
  void testConflictingEditsBlockAutomaticAndBulkSaves();
  void testOpeningAnotherPaneKeepsExternalChangesProtected();
  void testEditingAfterClosingOriginalGroup();
  void testSavingUpdatesTheOtherPane();
  void testStalePaneDoesNotOverwriteSilently();
  void testStalePaneCanSaveACopy();
  void testReloadingOnePanePreservesOtherEdits();
  void testEditAsTextKeepsAnOpenEditor();
  void testOpeningAFileKeepsEmptyDocuments();
  void testOlderFileOnDiskIsAnExternalChange();
  void testChangedSizeWithSameTimestampIsAnExternalChange();
  void testSameSizeAndTimestampDoNotHideAReplacement();
  void testSqlCompletionUsesItsOwnWindow();
  void testCompletionPopupCreatedOnDemand();
  void testGitGutterReplacesAndClearsMarkers();
  void testRestoredTabsDeferGitDiff();
  void testRevisionTabIsVisible();
  void testEditorPreferencesReachNewTabs();
  void testMultiCursorMatchesWholeCaseSensitiveWords();
  void testThemeReachesEveryWindow();
  void testEditedThemeSurvivesARestart();
  void testShortcutsComeFromTheMenus();
  void testWindowShortcuts();
  void testJumpsCountLinesNotRows();
  void testFailedJumpLeavesTheCaretAlone();
  void testFoldsNeverHideTheCaret();
  void testBackReturnsToTheExactPlace();
  void testReopeningAClosedTab();
  void testExplorerCanBeHidden();
  void testBreadcrumbFolderIsRevealed();
  void testToggleBringsACoveredPanelForward();
  void testProblemsPanelSurvivesARestart();
  void testSortingLinesKeepsThemWhole();
  void testCommentingKeepsTheCaretInPlace();
  void testApostrophesDoNotStopBracketPairing();
  void testLineSeparatorsSurviveASave();
  void testEveryCaretMovesAndPastes();
  void testEnterOnAFoldedLineShowsItsBody();
  void testAutosaveLeavesTheLineBeingTyped();
  void testUntitledTabKeepsItsLanguage();
  void testBreakpointsStayOnTheirCode();

private:
  QString write(const QString &name, const QByteArray &data);
  static QByteArray read(const QString &path);
  TextArea *editor() { return m_window->getCurrentTextArea(); }

  const QString m_originalDir = QDir::currentPath();
  QScopedPointer<QTemporaryDir> m_dir;
  QScopedPointer<MainWindow> m_window;
};

void TestMainWindow::init() {
  m_dir.reset(new QTemporaryDir);
  QVERIFY(m_dir->isValid());
  m_window.reset(new MainWindow);
  m_window->openPathsFromCommandLine({m_dir->path()});
}

void TestMainWindow::cleanup() {
  for (auto *tabs : m_window->allTabWidgets()) {
    for (int i = 0; i < tabs->count(); ++i) {
      if (auto *page = tabs->getPage(i); page && page->getTextArea())
        page->getTextArea()->document()->setModified(false);
    }
  }
  m_window.reset();
  QVERIFY(QDir::setCurrent(m_originalDir));
}

QString TestMainWindow::write(const QString &name, const QByteArray &data) {
  const QString path = m_dir->filePath(name);
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
    qFatal("cannot write test file");
  return path;
}

QByteArray TestMainWindow::read(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

static void answerNextPrompt(ThemedMessageBox::StandardButton answer) {
  QTimer::singleShot(0, qApp, [answer]() {
    auto *box =
        qobject_cast<ThemedMessageBox *>(QApplication::activeModalWidget());
    QVERIFY(box);
    auto *button = box->button(answer);
    if (!button)
      box->reject();
    QVERIFY(button);
    button->click();
  });
}

void TestMainWindow::testSavingAViewerTabLeavesTheFileAlone() {
  const QByteArray data = "name,amount\nKim,7\n";
  const QString path = write("data.csv", data);
  auto *tabs = m_window->currentTabWidget();
  const int count = tabs->count();
  m_window->openFileAndAddToNewTab(path);
  QCOMPARE(tabs->count(), count);
  QVERIFY(tabs->isViewerTab(tabs->currentIndex()));

  m_window->on_actionSave_triggered();
  QCOMPARE(read(path), data);
  QVERIFY(!m_window->writeOpenFileToDisk(path));
  QCOMPARE(read(path), data);
  QVERIFY(!editor());
  QVERIFY(!tabs->getCurrentPage()->getTextArea());
  const QString copy = m_dir->filePath("copy.csv");
  QVERIFY(!m_window->saveTabAs(tabs, tabs->currentIndex(), copy));
  QVERIFY(!QFile::exists(copy));
  QCOMPARE(tabs->getFilePath(tabs->currentIndex()), path);
}

void TestMainWindow::testSmallBinaryPreviewStaysReadOnly() {
  const QByteArray data("abc\0def", 7);
  const QString path = write("data.bin", data);
  answerNextPrompt(ThemedMessageBox::Yes);
  m_window->openFileAndAddToNewTab(path);
  QVERIFY(editor());
  QVERIFY(editor()->isReadOnly());
  QVERIFY(m_window->reloadOpenFileFromDisk(path));
  QVERIFY(editor()->isReadOnly());
  editor()->selectAll();
  editor()->transformToUppercase();
  QTest::keyClick(editor(), Qt::Key_Slash, Qt::ControlModifier);
  QCOMPARE(documentText(editor()->document()).toUtf8(), data);
  QVERIFY(!m_window->save(path, true));
  QCOMPARE(read(path), data);
}

void TestMainWindow::testPreviewTracksChangesAfterClosingFullEditor() {
  const QString path = write("data.log", "original");
  m_window->openFileAndAddToNewTab(path);
  auto *full = m_window->currentTabWidget();
  write("data.log", QByteArray("abc\0def", 7));
  answerNextPrompt(ThemedMessageBox::Yes);
  m_window->on_actionOpen_To_Side_triggered();
  QVERIFY(editor()->isFilePreview());
  full->forceCloseTab(full->currentIndex());

  const QByteArray line = QByteArray(256, 'x') + '\n';
  write("data.log",
        line.repeated(FileOpenGuard::PreviewBytes / line.size() + 1));
  QVERIFY(m_window->reloadOpenFileFromDisk(path));
  QVERIFY(editor()->isReadOnly());
  QVERIFY(!m_window->checkExternalModification(path));
}

void TestMainWindow::testEditingActionsFollowTheSelectedTab() {
  auto *save = m_window->findChild<QAction *>("actionSave");
  auto *paste = m_window->findChild<QAction *>("actionPaste");
  auto *copy = m_window->findChild<QAction *>("actionCopy");
  QVERIFY(save && paste && copy);
  m_window->openFileAndAddToNewTab(write("normal.txt", "original"));
  auto *tabs = m_window->currentTabWidget();
  const int normal = tabs->currentIndex();
  QVERIFY(save->isEnabled() && paste->isEnabled() && copy->isEnabled());
  m_window->openReadOnlyTab("history", "old version", {});
  QVERIFY(!save->isEnabled() && !paste->isEnabled());
  QVERIFY(copy->isEnabled());
  m_window->openFileAndAddToNewTab(write("view.csv", "a,b\n1,2\n"));
  QVERIFY(!save->isEnabled() && !paste->isEnabled() && !copy->isEnabled());
  tabs->setCurrentIndex(normal);
  QVERIFY(save->isEnabled() && paste->isEnabled() && copy->isEnabled());
}

void TestMainWindow::testFailedReadLeavesCurrentTabAlone() {
  const QString first = write("first.txt", "keep me");
  m_window->openFileAndAddToNewTab(first);
  auto *tabs = m_window->currentTabWidget();
  const int count = tabs->count();
  const QString path = write("gone.bin", QByteArray("a\0b", 3));
  // The file can disappear while the preview prompt is open.
  QTimer::singleShot(0, m_window.data(), [path]() {
    QVERIFY(QFile::remove(path));
    answerNextPrompt(ThemedMessageBox::Ok);
  });
  answerNextPrompt(ThemedMessageBox::Yes);
  m_window->openFileAndAddToNewTab(path);
  QCOMPARE(tabs->count(), count);
  QCOMPARE(tabs->getFilePath(tabs->currentIndex()), first);
  QCOMPARE(editor()->toPlainText(), QString("keep me"));
}

void TestMainWindow::testOpeningAFileKeepsEmptyRevisionTabs() {
  m_window->openReadOnlyTab({}, "empty @ abc", {});
  QPointer<TextArea> revision = editor();
  m_window->openFileAndAddToNewTab(write("other.txt", "content"));
  QVERIFY(revision && revision != editor());
  QVERIFY(revision->isReadOnly());
  QVERIFY(revision->document()->isEmpty());
}

void TestMainWindow::testSaveKeepsNoBreakSpaces() {
  const QString path = write("text.txt", "10\u00a0km\n");
  m_window->openFileAndAddToNewTab(path);
  editor()->appendPlainText("x");
  QVERIFY(m_window->save(path));
  QVERIFY(read(path).startsWith("10\u00a0km\n"));
  QCOMPARE(documentText(editor()->document()).at(2), QChar(0xa0));
}

void TestMainWindow::testNavigatingDoesNotRewritePythonText() {
  const QString text = QStringLiteral("\t# 10\u00a0km\n");
  editor()->setLanguage("python");
  editor()->setPlainText(text);
  QTest::keyClick(editor(), Qt::Key_Right);
  QCOMPARE(documentText(editor()->document()), text);
  QVERIFY(!editor()->changesUnsaved());
  QTest::keyClicks(editor(), "x");
  QVERIFY(documentText(editor()->document()).contains(QChar(0xa0)));
}

void TestMainWindow::testPythonTabsAfterOrdinaryTyping() {
  editor()->setLanguage("python");
  editor()->setTabWidth(4);
  editor()->setPlainText("ab");
  editor()->moveCursor(QTextCursor::End);
  QTest::keyClicks(editor(), "c");
  editor()->insertPlainText("\t");
  QTest::keyClicks(editor(), "d");
  QCOMPARE(editor()->toPlainText(), QString("abc d"));

  editor()->insertPlainText("\nx\t");
  QTest::keyClicks(editor(), "y");
  QCOMPARE(editor()->toPlainText(), QString("abc d\nx   y"));
  editor()->undo();
  QVERIFY(editor()->toPlainText().contains('\t'));
  editor()->moveCursor(QTextCursor::End);
  QTest::keyClicks(editor(), "z");
  QCOMPARE(editor()->toPlainText(), QString("abc d\nx   yz"));
}

void TestMainWindow::testPairingAfterEarlierEdits() {
  editor()->setLanguage("cpp");
  editor()->setPlainText("head\nf");
  editor()->moveCursor(QTextCursor::End);
  QTest::keyClicks(editor(), "(");
  QCOMPARE(editor()->toPlainText(), QString("head\nf()"));
  QCOMPARE(editor()->m_pairScanStart, 5);

  QTextCursor start(editor()->document());
  start.insertText("/*");
  QCOMPARE(editor()->m_pairScanStart, 0);
  editor()->moveCursor(QTextCursor::End);
  QTest::keyClicks(editor(), "((");
  QCOMPARE(editor()->toPlainText(), QString("/*head\nf()(("));

  editor()->setLanguage("python");
  QTest::keyClicks(editor(), "(");
  QCOMPARE(editor()->toPlainText(), QString("/*head\nf()((()"));
}

void TestMainWindow::testSaveAllWritesDirtyEditorsAcrossGroups() {
  const QString first = write("first.txt", "one");
  const QString second = write("second.txt", "two");
  const QString table = write("table.csv", "a,b\n1,2\n");
  m_window->openFileAndAddToNewTab(first);
  editor()->insertPlainText("first ");
  m_window->m_splitEditorContainer->splitHorizontal();
  m_window->openFileAndAddToNewTab(second);
  editor()->insertPlainText("second ");
  m_window->openFileAndAddToNewTab(table);
  auto *saveAll = m_window->findChild<QAction *>("actionSave_All");
  QVERIFY(saveAll);
  saveAll->trigger();
  QCOMPARE(read(first), QByteArray("first one"));
  QCOMPARE(read(second), QByteArray("second two"));
  QCOMPARE(read(table), QByteArray("a,b\n1,2\n"));
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 0);
}

void TestMainWindow::testCancelledSaveStopsLaunch() {
  const QString path = write("script.txt", "before");
  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("draft ");
  write("script.txt", "new disk version");
  answerNextPrompt(ThemedMessageBox::Cancel);
  QVERIFY(!m_window->prepareLaunchWorkspace(path));
  QCOMPARE(read(path), QByteArray("new disk version"));
  QCOMPARE(editor()->toPlainText(), QString("draft before"));
  QVERIFY(editor()->changesUnsaved());
}

#ifndef Q_OS_WIN
void TestMainWindow::testLaunchAfterChangingProject() {
  const QString root = m_dir->path();
  QTemporaryDir other;
  QVERIFY(other.isValid());
  Terminal *tab = m_window->launchTerminal("Server", root, true);
  QVERIFY(tab);
  MainWindow::TerminalLaunch launch;
  launch.title = "Server";
  launch.program = "/bin/sh";
  launch.arguments = {"-c", "read answer"};
  launch.workingDirectory = root;
  launch.after = "touch stale-post-command";
  m_window->startTerminalLaunch(tab, launch);
  QTRY_VERIFY(tab->hasActiveRunProcess());

  m_window->setProjectRootPath(other.path());
  QVERIFY(m_window->isTerminalBusy(tab));
  auto *current = m_window->launchTerminal("Server", other.path(), true);
  QVERIFY(current && current != tab);
  QVERIFY(tab->hasActiveRunProcess());
  tab->stopProcess();
  QVERIFY(!m_window->isTerminalBusy(tab));
  QVERIFY(!QFileInfo::exists(m_dir->filePath("stale-post-command")));
}

void TestMainWindow::testVimSetupPreviewAndSave() {
  auto &settings = SettingsManager::instance();
  const auto previous = settings.getValue("vimProfiles");
  auto restore = qScopeGuard([&]() {
    settings.setValue("vimProfiles", previous);
    settings.saveSettings();
  });
  settings.setValue("vimProfiles", QVariantMap{});
  const auto script = write("test editor", R"sh(#!/bin/sh
printf '%s\n' "$PWD" "$NVIM_APPNAME" "$@" > "$0.invocation"
)sh");
  QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::ExeOwner));
  const QString init = write("startup file.vim", "set number\n");
  const auto path = write("draft.txt", "original\n");
  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("draft");
  auto *action = m_window->findChild<QAction *>("actionVim_Setup");
  QVERIFY(action);
  action->trigger();
  QPointer<VimSetupDialog> setup = m_window->findChild<VimSetupDialog *>();
  QVERIFY(setup);
  setup->selectEditor(true);
  auto *page = setup->findChild<QWidget *>("neovimProfile");
  QVERIFY(page);
  auto *binary = page->findChild<QLineEdit *>("editorExecutable");
  auto *startup = page->findChild<QLineEdit *>("startupFile");
  auto *name = page->findChild<QLineEdit *>("nvimAppName");
  auto *test = setup->findChild<QPushButton *>("tryVimProfile");
  auto *buttons = setup->findChild<QDialogButtonBox *>();
  QVERIFY(binary && startup && name && test && buttons);
  binary->setText(script);
  name->setText("nvim-test");
  startup->setText("missing.vim");
  buttons->button(QDialogButtonBox::Save)->click();
  QVERIFY(setup->isVisible());
  QVERIFY(VimProfile::load(true).executable.isEmpty());
  startup->setText(init);
  test->click();
  const auto marker = script + ".invocation";
  const auto args = QByteArray("\nnvim-test\n-u\n") + QFile::encodeName(init) + "\n";
  QTRY_COMPARE(read(marker), QFile::encodeName(QDir::homePath()) + args);
  QTRY_VERIFY(!m_window->findChild<VimSession *>());
  QVERIFY(VimProfile::load(true).executable.isEmpty());
  QCOMPARE(read(path), QByteArray("original\n"));
  QVERIFY(editor()->changesUnsaved());

  buttons->button(QDialogButtonBox::Save)->click();
  QTRY_VERIFY(setup.isNull());
  QCOMPARE(VimProfile::load(true).executable, script);
  QVERIFY(VimProfile::load(false).executable.isEmpty());
  answerNextPrompt(ThemedMessageBox::Yes);
  m_window->openVimSession(true);
  QTRY_COMPARE(read(marker), QFile::encodeName(m_dir->path()) + args +
                                "+1\n--\n" + QFile::encodeName(path) + "\n");
  QTRY_VERIFY(!m_window->findChild<VimSession *>());
  QCOMPARE(read(path), QByteArray("draftoriginal\n"));
}

void TestMainWindow::testOpenInNeovim() {
  // A stand-in captures the real argv and working directory. No shell
  // expansion is allowed, even for an option-like name with metacharacters.
  const QString script = write("nvim", R"sh(#!/bin/sh
printf '%s\n' "$PWD" "$@" > launch.txt
read -r answer
printf 'updated\n' > "$3"
)sh");
  QVERIFY(QFile::setPermissions(script, QFile::ReadOwner | QFile::ExeOwner));
  const QByteArray oldPath = qgetenv("PATH");
  const auto restore = qScopeGuard([&]() { qputenv("PATH", oldPath); });
  qputenv("PATH", QFile::encodeName(m_dir->path()) + ":" + oldPath);

  QVERIFY(QDir(m_dir->path()).mkpath("src"));
  const QString path = write("src/-test $(echo unwanted).txt", "one\ntwo\n");
  m_window->openFileAndAddToNewTab(path);
  editor()->moveCursor(QTextCursor::Down);
  editor()->insertPlainText("draft ");
  auto *action = m_window->findChild<QAction *>("actionOpen_in_Neovim");
  QVERIFY(action);
  answerNextPrompt(ThemedMessageBox::Cancel);
  action->trigger();
  QVERIFY(!m_window->findChild<VimSession *>());
  QVERIFY(editor()->changesUnsaved());
  QCOMPARE(read(path), QByteArray("one\ntwo\n"));

  answerNextPrompt(ThemedMessageBox::Yes);
  action->trigger();
  QPointer<VimSession> session = m_window->findChild<VimSession *>();
  QVERIFY(session && session->isRunning());
  QCOMPARE(read(path), QByteArray("one\ndraft two\n"));
  const QByteArray expected = QFile::encodeName(m_dir->path()) + "\n+2\n--\n" +
                              QFile::encodeName(path) + "\n";
  QTRY_COMPARE(read(m_dir->filePath("launch.txt")), expected);
  answerNextPrompt(ThemedMessageBox::No);
  QVERIFY(!session->close());
  answerNextPrompt(ThemedMessageBox::No);
  QVERIFY(!m_window->close());
  QVERIFY(session && session->isRunning());
  session->sendText("finish", true);
  QTRY_VERIFY(session.isNull());
  QTRY_COMPARE(editor()->toPlainText(), QString("updated\n"));
  QVERIFY(!editor()->changesUnsaved());

  action->trigger();
  session = m_window->findChild<VimSession *>();
  QVERIFY(session && session->isRunning());
  answerNextPrompt(ThemedMessageBox::Yes);
  QVERIFY(m_window->close());
  QTRY_VERIFY(session.isNull());
}
#endif

void TestMainWindow::testRenameKeepsEncodingAndLineEndings() {
  const QString path = write("old.txt", "caf\xe9\r\nbar\r\n");
  const QString renamed = m_dir->filePath("new.txt");
  m_window->openFileAndAddToNewTab(path);
  QVERIFY(QFile::rename(path, renamed));
  m_window->retargetOpenPaths(path, renamed);
  QVERIFY(!m_window->m_documentVersions.contains(path));
  QVERIFY(m_window->m_documentVersions.contains(renamed));
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("baz");
  QVERIFY(m_window->save(renamed));
  QCOMPARE(read(renamed), QByteArray("caf\xe9\r\nbar\r\nbaz"));
}

void TestMainWindow::testSaveAsRetiresOldPath() {
  const QString original = write("before.txt", "caf\xe9\r\n");
  const QString copy = m_dir->filePath("after.txt");
  m_window->openFileAndAddToNewTab(original);
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("edited");
  auto *tabs = m_window->currentTabWidget();
  QVERIFY(m_window->saveTabAs(tabs, tabs->currentIndex(), copy));
  QCOMPARE(tabs->getFilePath(tabs->currentIndex()), copy);
  QCOMPARE(read(original), QByteArray("caf\xe9\r\n"));
  QCOMPARE(read(copy), QByteArray("caf\xe9\r\nedited"));
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 0);
  QVERIFY(!m_window->m_fileFormats.contains(original));
  QVERIFY(!m_window->m_documentVersions.contains(original));
  QVERIFY(m_window->m_fileFormats.contains(copy));
}

void TestMainWindow::testSaveCleanupOnlyAppliesAfterSuccess() {
  auto &settings = SettingsManager::instance();
  const auto trim = settings.getValue("trimTrailingWhitespace", false);
  const auto newline = settings.getValue("insertFinalNewline", false);
  const auto restore = qScopeGuard([&] {
    settings.setValue("trimTrailingWhitespace", trim);
    settings.setValue("insertFinalNewline", newline);
    settings.saveSettings();
  });
  settings.setValue("trimTrailingWhitespace", true);
  settings.setValue("insertFinalNewline", true);

  const QString path = write("original.txt", "original\n");
  m_window->openFileAndAddToNewTab(path);
  const QString draft = QStringLiteral("line\u00a0  \t\nnext  ");
  editor()->selectAll();
  editor()->insertPlainText(draft);
  auto *tabs = m_window->currentTabWidget();
  const int revision = editor()->document()->revision();
  answerNextPrompt(ThemedMessageBox::Ok);
  QVERIFY(!m_window->saveTabAs(tabs, tabs->currentIndex(),
                               m_dir->filePath("missing/copy.txt")));
  QCOMPARE(tabs->getFilePath(tabs->currentIndex()), path);
  QCOMPARE(read(path), QByteArray("original\n"));
  QCOMPARE(documentText(editor()->document()), draft);
  QCOMPARE(editor()->document()->revision(), revision);
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 1);

  auto caret = editor()->textCursor();
  caret.setPosition(draft.indexOf("next"));
  caret.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 2);
  editor()->setTextCursor(caret);
  QVERIFY(m_window->save(path));
  const QString clean = QStringLiteral("line\u00a0\nnext\n");
  QCOMPARE(documentText(editor()->document()), clean);
  QCOMPARE(read(path), clean.toUtf8());
  QCOMPARE(editor()->textCursor().selectedText(), QString("ne"));
  QVERIFY(!editor()->changesUnsaved());
  editor()->undo();
  QCOMPARE(documentText(editor()->document()), draft);
  QVERIFY(editor()->changesUnsaved());
}

void TestMainWindow::testClosingWithoutSavingCancelsAutoSave() {
  const QString path = write("discard.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("discard me");
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 1);
  m_window->autoSaveManager->setEnabled(true);
  QTimer::singleShot(0, m_window.data(), [this] {
    QVERIFY(QApplication::activeModalWidget());
    QVERIFY(QMetaObject::invokeMethod(m_window->autoSaveManager, "onTimer"));
  });
  answerNextPrompt(ThemedMessageBox::No);
  QVERIFY(m_window->currentTabWidget()->closeCurrentTab());
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 0);
  QCOMPARE(read(path), QByteArray("original"));
}

void TestMainWindow::testUndoInOtherPaneKeepsAutoSavePending() {
  const QString path = write("shared.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  auto *left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  left->insertPlainText("keep ");
  editor()->insertPlainText("discard ");
  editor()->undo();
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 1);
  m_window->autoSaveManager->saveAllPending();
  QCOMPARE(read(path), QByteArray("keep original"));
  QCOMPARE(m_window->autoSaveManager->pendingCount(), 0);
}

void TestMainWindow::testConflictingEditsBlockAutomaticAndBulkSaves() {
  const QString path = write("shared.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  auto *left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  left->insertPlainText("left ");
  editor()->insertPlainText("right ");
  m_window->autoSaveManager->saveAllPending();
  QCOMPARE(read(path), QByteArray("original"));
  answerNextPrompt(ThemedMessageBox::Ok);
  QVERIFY(!m_window->saveModifiedFiles(MainWindow::SaveScope::AllEditors));
  QCOMPARE(read(path), QByteArray("original"));
  QCOMPARE(left->toPlainText(), QString("left original"));
  QCOMPARE(editor()->toPlainText(), QString("right original"));
  QVERIFY(left->changesUnsaved());
  QVERIFY(editor()->changesUnsaved());
}

void TestMainWindow::testOpeningAnotherPaneKeepsExternalChangesProtected() {
  const QString path = write("shared.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  auto *left = editor();
  left->insertPlainText("draft ");
  write("shared.txt", "changed on disk");
  m_window->on_actionOpen_To_Side_triggered();
  QCOMPARE(editor()->toPlainText(), QString("changed on disk"));
  QCOMPARE(left->toPlainText(), QString("draft original"));
  m_window->autoSaveManager->saveAllPending();
  QCOMPARE(read(path), QByteArray("changed on disk"));
  QVERIFY(left->changesUnsaved());
}

void TestMainWindow::testEditingAfterClosingOriginalGroup() {
  const QString path = write("shared.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  QPointer<LightpadTabWidget> initial = m_window->currentTabWidget();
  m_window->on_actionOpen_To_Side_triggered();
  auto *remaining = m_window->currentTabWidget();
  m_window->m_splitEditorContainer->setCurrentTabWidget(initial);
  QVERIFY(m_window->m_splitEditorContainer->closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(initial.isNull());
  QCOMPARE(m_window->currentTabWidget(), remaining);
  QVERIFY(remaining->property("lightpadSidebarHost").toBool());
  QVERIFY(editor());
  editor()->insertPlainText("edited ");
  m_window->on_actionSave_triggered();
  QCOMPARE(read(path), QByteArray("edited original"));
}

void TestMainWindow::testSavingUpdatesTheOtherPane() {
  const QString path = write("shared.txt", "one\n");
  m_window->openFileAndAddToNewTab(path);
  QPointer<TextArea> left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  QPointer<TextArea> right = editor();
  QVERIFY(right && left != right);

  right->moveCursor(QTextCursor::End);
  right->insertPlainText("two\n");
  QVERIFY(m_window->save(path));
  QCOMPARE(left->toPlainText(), QString("one\ntwo\n"));
  QVERIFY(!left->document()->isModified());
  // The pane that followed can save its own edit without losing anything.
  left->moveCursor(QTextCursor::End);
  left->insertPlainText("three\n");
  QVERIFY(m_window->save(path));
  QCOMPARE(read(path), QByteArray("one\ntwo\nthree\n"));
}

void TestMainWindow::testStalePaneDoesNotOverwriteSilently() {
  const QString path = write("shared.txt", "one\n");
  m_window->openFileAndAddToNewTab(path);
  QPointer<TextArea> left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  QPointer<TextArea> right = editor();
  left->insertPlainText("left ");
  right->insertPlainText("right ");
  QVERIFY(m_window->save(path));
  QCOMPARE(read(path), QByteArray("right one\n"));
  QCOMPARE(left->toPlainText(), QString("left one\n"));
  QVERIFY(left->document()->isModified());
  // An automatic save has nobody to ask, so it must leave the file alone.
  m_window->m_splitEditorContainer->focusNextGroup();
  QCOMPARE(editor(), left.data());
  QVERIFY(!m_window->save(path, true));
  QCOMPARE(read(path), QByteArray("right one\n"));
}

void TestMainWindow::testStalePaneCanSaveACopy() {
  const QString path = write("shared.txt", "first");
  const QString copy = m_dir->filePath("copy.txt");
  m_window->openFileAndAddToNewTab(path);
  auto *left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  left->insertPlainText("left ");
  editor()->insertPlainText("right ");
  QVERIFY(m_window->save(path));
  m_window->m_splitEditorContainer->focusNextGroup();
  auto *tabs = m_window->currentTabWidget();
  // No overwrite decision is needed for an unrelated destination.
  QTimer::singleShot(0, left, [] {
    if (auto *box =
            qobject_cast<ThemedMessageBox *>(QApplication::activeModalWidget()))
      box->reject();
  });
  QVERIFY(m_window->saveTabAs(tabs, tabs->currentIndex(), copy));
  QCOMPARE(read(path), QByteArray("right first"));
  QCOMPARE(read(copy), QByteArray("left first"));
  QVERIFY(!left->changesUnsaved());
}

void TestMainWindow::testReloadingOnePanePreservesOtherEdits() {
  const QString path = write("shared.txt", "initial");
  m_window->openFileAndAddToNewTab(path);
  auto *left = editor();
  m_window->on_actionOpen_To_Side_triggered();
  left->insertPlainText("left ");
  editor()->insertPlainText("right ");
  write("shared.txt", "updated on disk");
  answerNextPrompt(ThemedMessageBox::No);
  QVERIFY(!m_window->save(path));
  QCOMPARE(editor()->toPlainText(), QString("updated on disk"));
  QVERIFY(!editor()->changesUnsaved());
  QCOMPARE(left->toPlainText(), QString("left initial"));
  QVERIFY(left->changesUnsaved());
  m_window->autoSaveManager->saveAllPending();
  QCOMPARE(read(path), QByteArray("updated on disk"));
}

void TestMainWindow::testEditAsTextKeepsAnOpenEditor() {
  const QString path = write("data.csv", "a,b\n1,2\n");
  m_window->openFileAndAddToNewTab(path);
  m_window->openCsvAsText(path);
  QPointer<TextArea> area = editor();
  auto *tabs = m_window->currentTabWidget();
  QVERIFY(!tabs->isViewerTab(tabs->currentIndex()));
  area->insertPlainText("draft");
  m_window->openCsvAsText(path);
  QVERIFY(area);
  QCOMPARE(editor(), area.data());
  QVERIFY(area->toPlainText().startsWith("draft"));
}

void TestMainWindow::testOpeningAFileKeepsEmptyDocuments() {
  const QString empty = write("__init__.txt", "");
  const QString other = write("other.txt", "text");
  m_window->openFileAndAddToNewTab(empty);
  auto *tabs = m_window->currentTabWidget();
  const int count = tabs->count();
  m_window->openFileAndAddToNewTab(other);
  QCOMPARE(tabs->count(), count + 1);
  QVERIFY(!m_window->editorTabs(empty).isEmpty());
}

void TestMainWindow::testOlderFileOnDiskIsAnExternalChange() {
  const QString path = write("restored.txt", "new\n");
  m_window->openFileAndAddToNewTab(path);
  QVERIFY(!m_window->checkExternalModification(path));
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadWrite));
  QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-3),
                           QFileDevice::FileModificationTime));
  file.close();
  QVERIFY(m_window->checkExternalModification(path));
}

void TestMainWindow::testChangedSizeWithSameTimestampIsAnExternalChange() {
  const QString path = write("changed.txt", "original");
  m_window->openFileAndAddToNewTab(path);
  const QDateTime timestamp = QFileInfo(path).lastModified();
  editor()->insertPlainText("local ");
  write("changed.txt", "different size");
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadWrite));
  QVERIFY(file.setFileTime(timestamp, QFileDevice::FileModificationTime));
  file.close();
  QVERIFY(m_window->checkExternalModification(path));
  QVERIFY(!m_window->save(path, true));
  QCOMPARE(read(path), QByteArray("different size"));
}

void TestMainWindow::testSameSizeAndTimestampDoNotHideAReplacement() {
  const QString path = write("same.txt", "before");
  m_window->openFileAndAddToNewTab(path);
  const QDateTime timestamp = QFileInfo(path).lastModified();
  editor()->insertPlainText("local ");
  write("same.txt", "edited");
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadWrite));
  QVERIFY(file.setFileTime(timestamp, QFileDevice::FileModificationTime));
  file.close();
  QVERIFY(m_window->checkExternalModification(path));
  m_window->autoSaveManager->saveAllPending();
  QCOMPARE(read(path), QByteArray("edited"));
  QCOMPARE(editor()->toPlainText(), QString("local before"));
  QVERIFY(editor()->changesUnsaved());
}

void TestMainWindow::testCompletionPopupCreatedOnDemand() {
  auto *area = editor();
  QVERIFY(area->completionEngine());
  area->setLanguage("cpp");
  QVERIFY(!area->m_completionWidget);
  m_window->show();
  m_window->activateWindow();
  area->setFocus();
  QTRY_VERIFY(area->hasFocus());

  area->m_lastCompletionRequestPosition = area->textCursor().position();
  area->m_lastCompletionRequestRevision = area->textVersion();
  area->onCompletionsReady({});
  QVERIFY(!area->m_completionWidget);
  CompletionItem item;
  item.label = "return";
  area->onCompletionsReady({item});
  auto *popup = area->m_completionWidget;
  QVERIFY(popup);
  QCOMPARE(popup->count(), 1);
  area->hideCompletionPopup();
  area->onCompletionsReady({item});
  QCOMPARE(area->m_completionWidget, popup);
}

void TestMainWindow::testRestoredTabsDeferGitDiff() {
  QCOMPARE(QProcess::execute("git", {"init", "-q", m_dir->path()}), 0);
  m_window->setProjectRootPath(m_dir->path());
  auto *git = m_window->getGitIntegration();
  QVERIFY(git && git->isValidRepository());
  const QString first = write("first.txt", "a");
  const QString second = write("second.txt", "b");
  const auto queried = [git](const QString &name) {
    for (const auto &command : git->commandHistory()) {
      if (command.args.value(0) == "diff" && command.args.contains("-U0") &&
          command.args.last() == name)
        return true;
    }
    return false;
  };
  m_window->m_restoringSession = true;
  git->clearCommandHistory();
  m_window->openFileAndAddToNewTab(first);
  auto *tabs = m_window->currentTabWidget();
  const int index = tabs->currentIndex();
  m_window->openFileAndAddToNewTab(second);
  m_window->m_restoringSession = false;
  QVERIFY(!queried("first.txt"));
  QVERIFY(!queried("second.txt"));
  tabs->setCurrentIndex(index);
  QVERIFY(queried("first.txt"));
}

void TestMainWindow::testGitGutterReplacesAndClearsMarkers() {
  editor()->setPlainText("first\nsecond\n");
  editor()->showLineNumbers(true);
  auto *gutter = editor()->lineNumberArea;
  QVERIFY(gutter);
  const auto strip = [gutter] {
    return gutter->grab(QRect(0, 0, 3, gutter->height())).toImage();
  };
  editor()->clearGitDiffLines();
  const auto empty = strip();
  QVERIFY(!empty.isNull());
  editor()->setGitDiffLines({{2, 0}, {1, 0}, {1, 1}});
  const auto marked = strip();
  QVERIFY(marked != empty);
  editor()->setGitDiffLines({{1, 1}, {2, 0}});
  QCOMPARE(strip(), marked);
  editor()->clearGitDiffLines();
  QCOMPARE(strip(), empty);
}

void TestMainWindow::testSqlCompletionUsesItsOwnWindow() {
  const QString query =
      "WITH recent AS (SELECT 1 AS amount) SELECT r.am FROM recent r";
  m_window->openFileAndAddToNewTab(write("query.sql", query.toUtf8()));
  const auto ctx = CompletionContext::createInvoked(
      editor()->getDocumentUri(), "sql", "am", 0, query.indexOf(" FROM"));
  const auto provider =
      editor()->completionEngine()->localProviders().getProvider("sql");
  QVERIFY(provider);
  auto hasAmount = [&] {
    QList<CompletionItem> items;
    provider->requestCompletions(ctx,
                                 [&](const auto &result) { items = result; });
    return std::any_of(
        items.cbegin(), items.cend(),
        [](const CompletionItem &item) { return item.label == "amount"; });
  };
  {
    MainWindow second;
    second.openSqlInEditor("other", "SELECT 2");
    const auto other = second.getCurrentTextArea()
                           ->completionEngine()
                           ->localProviders()
                           .getProvider("sql");
    QVERIFY(other && other != provider);
    QVERIFY(hasAmount());
  }
  QVERIFY(hasAmount());
}

void TestMainWindow::testRevisionTabIsVisible() {
  m_window->openReadOnlyTab("old text", "file @ abc", QString());
  auto *tabs = m_window->currentTabWidget();
  QCOMPARE(tabs->tabText(tabs->currentIndex()), QString("file @ abc"));
  QVERIFY(tabs->currentIndex() < tabs->count() - 1);
  QCOMPARE(editor()->toPlainText(), QString("old text"));
}

void TestMainWindow::testEditorPreferencesReachNewTabs() {
  m_window->showLineNumbers(false);
  m_window->setAutoIndent(false);
  m_window->openFileAndAddToNewTab(write("a.txt", "a"));
  QVERIFY(!editor()->showLineNumberArea);
  QVERIFY(!editor()->autoIndent);
  QVERIFY(!m_window->getSettings().autoIndent);
  m_window->showLineNumbers(true);
  m_window->setAutoIndent(true);
  QVERIFY(editor()->autoIndent);
}

void TestMainWindow::testMultiCursorMatchesWholeCaseSensitiveWords() {
  QPlainTextEdit edit;
  edit.setPlainText("item Item items item");
  MultiCursorHandler cursors(&edit);
  cursors.addCursorsToAllOccurrences();
  QCOMPARE(cursors.cursorCount(), 2);

  cursors.clearExtraCursors();
  edit.setPlainText("item Item items item");
  for (int i = 0; i < 4; ++i)
    cursors.addCursorAtNextOccurrence();
  QCOMPARE(cursors.cursorCount(), 2);
  cursors.applyToAllCursors([](QTextCursor &c) { c.insertText("x"); });
  QCOMPARE(edit.toPlainText(), QString("x Item items x"));

  cursors.clearExtraCursors();
  edit.setPlainText("))");
  edit.moveCursor(QTextCursor::Right, QTextCursor::KeepAnchor);
  cursors.addCursorsToAllOccurrences();
  QCOMPARE(cursors.cursorCount(), 2);

  cursors.clearExtraCursors();
  edit.setPlainText("a\nb");
  edit.moveCursor(QTextCursor::Start);
  cursors.addCursorBelow();
  cursors.addCursorAbove();
  QCOMPARE(cursors.cursorCount(), 2);
}

void TestMainWindow::testThemeReachesEveryWindow() {
  ThemeEngine &engine = ThemeEngine::instance();
  MainWindow second;
  m_window->setTheme(engine.themeByName("Dracula"));
  m_window->setTheme(engine.themeByName("Daylight"));
  const QColor expected = engine.activeTheme().toClassicTheme().backgroundColor;
  QCOMPARE(m_window->getTheme().backgroundColor, expected);
  QCOMPARE(second.getTheme().backgroundColor, expected);

  // Panels made later start with the theme that is already active.
  second.showProblemsPanel();
  QCOMPARE(second.problemsPanel->styleSheet(),
           UIStyleHelper::panelStyle(second.getTheme(), "problemsPanel"));
}

void TestMainWindow::testEditedThemeSurvivesARestart() {
  ThemeEngine &engine = ThemeEngine::instance();
  const ThemeDefinition original = engine.themeByName("Nord");
  ThemeDefinition edited = original;
  edited.colors.accentPrimary = QColor("#123456");
  m_window->setTheme(edited);
  QCOMPARE(engine.themeByName("Nord").colors.accentPrimary,
           original.colors.accentPrimary);

  m_window->saveSettings();
  engine.setActiveTheme("Dracula");
  MainWindow restarted;
  QCOMPARE(engine.activeThemeSource().colors.accentPrimary, QColor("#123456"));
  QCOMPARE(engine.activeThemeSource().name, QString("Nord"));
  engine.setActiveTheme("Nord");
}

void TestMainWindow::testShortcutsComeFromTheMenus() {
  ShortcutsDialog dialog(m_window.data());
  dialog.setAttribute(Qt::WA_DeleteOnClose, false);
  auto *tree = dialog.findChild<QTreeWidget *>("shortcutsList");
  auto *search = dialog.findChild<QLineEdit *>("shortcutsSearch");
  QVERIFY(tree && search);

  QSet<QString> keys;
  QStringList visible;
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    if (!(*it)->parent())
      continue;
    QVERIFY2(!keys.contains((*it)->text(1)), qPrintable((*it)->text(1)));
    keys.insert((*it)->text(1));
  }
  QVERIFY(keys.contains("Ctrl+N")); // from a menu
  QVERIFY(keys.contains("Ctrl+P")); // from the editor

  search->setText("redo");
  for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::NotHidden);
       *it; ++it) {
    if ((*it)->parent())
      visible << (*it)->text(0);
  }
  QCOMPARE(visible, QStringList{"Redo"});

  // Running a row does what its menu entry does.
  m_window->openFileAndAddToNewTab(write("undo.txt", "a"));
  editor()->insertPlainText("b");
  editor()->undo();
  QCOMPARE(editor()->toPlainText(), QString("a"));
  QTest::keyClick(search, Qt::Key_Return);
  QTRY_COMPARE(editor()->toPlainText(), QString("ba"));
}

void TestMainWindow::testWindowShortcuts() {
  for (const char *name : {"a.txt", "b.txt", "c.txt"})
    m_window->openFileAndAddToNewTab(write(name, name));
  auto *tabs = m_window->currentTabWidget();
  QCOMPARE(tabs->currentIndex(), 2);
  QTest::keyClick(editor(), Qt::Key_1, Qt::ControlModifier);
  QCOMPARE(tabs->currentIndex(), 0);
  // The tab after the last file only holds the button that adds one.
  QTest::keyClick(editor(), Qt::Key_4, Qt::ControlModifier);
  QCOMPARE(tabs->currentIndex(), 0);
  QTest::keyClick(editor(), Qt::Key_Tab, Qt::ControlModifier);
  QCOMPARE(tabs->currentIndex(), 1);
  QCOMPARE(editor()->toPlainText(), QString("b.txt"));

  QVERIFY(!m_window->isFullScreen());
  QTest::keyClick(editor(), Qt::Key_F11);
  QVERIFY(m_window->isFullScreen());
  QTest::keyClick(editor(), Qt::Key_F11);
  QVERIFY(!m_window->isFullScreen());

  const auto keys = [this](const char *action) {
    return m_window->findChild<QAction *>(action)->shortcut().toString();
  };
  QCOMPARE(keys("actionOpen_File"), QString("Ctrl+O"));
  QCOMPARE(keys("actionQuit"), QString("Ctrl+Q"));
  QCOMPARE(keys("actionReset_Font_Size"), QString("Ctrl+0"));
}

void TestMainWindow::testJumpsCountLinesNotRows() {
  QByteArray text;
  for (int i = 0; i < 40; ++i)
    text += QByteArray(600, 'x') + '\n';
  const QString path = write("wrapped.txt", text);
  m_window->openFileAndAddToNewTab(path);
  editor()->setWordWrapEnabled(true);
  m_window->showProblemsPanel();
  emit m_window->problemsPanel->problemClicked(path, 20, 3);
  QCOMPARE(editor()->textCursor().blockNumber(), 20);
  QCOMPARE(editor()->textCursor().positionInBlock(), 3);
}

void TestMainWindow::testFailedJumpLeavesTheCaretAlone() {
  const QString path = write("here.txt", "one\ntwo\nthree\n");
  m_window->openFileAndAddToNewTab(path);
  QVERIFY(!m_window->goToLocation(m_dir->filePath("gone.txt"), 2, 0));
  QCOMPARE(editor()->textCursor().position(), 0);
}

void TestMainWindow::testFoldsNeverHideTheCaret() {
  m_window->openFileAndAddToNewTab(
      write("fold.cpp", "int main() {\n  if (1) {\n    a();\n  }\n}\n"));
  const auto caretIsVisible = [this]() {
    return editor()->textCursor().block().isVisible();
  };
  QVERIFY(m_window->goToLocation({}, 2, 4));
  editor()->foldAll();
  QVERIFY(caretIsVisible());
  QCOMPARE(editor()->textCursor().blockNumber(), 0);

  // Nested folds open too.
  QVERIFY(m_window->goToLocation({}, 2, 4));
  QCOMPARE(editor()->textCursor().blockNumber(), 2);
  QVERIFY(caretIsVisible());

  editor()->foldAll();
  QVERIFY(editor()->find("a()"));
  QVERIFY(caretIsVisible());

  editor()->foldAll();
  editor()->selectAll();
  QVERIFY(!editor()->document()->findBlockByNumber(2).isVisible());
}

void TestMainWindow::testBackReturnsToTheExactPlace() {
  const QString first = write("first.txt", QByteArray("line\n").repeated(50));
  const QString second = write("second.txt", QByteArray("line\n").repeated(50));
  m_window->openFileAndAddToNewTab(first);
  QVERIFY(m_window->goToLocation({}, 10, 2));
  QVERIFY(m_window->goToLocation({}, 12, 1)); // near, but still a jump
  m_window->openFileAndAddToNewTab(second);
  QVERIFY(m_window->goToLocation({}, 30, 0));

  const auto place = [this]() {
    return QStringLiteral("%1:%2")
        .arg(QFileInfo(m_window->activeEditorFilePath()).baseName())
        .arg(editor()->textCursor().blockNumber());
  };
  m_window->navigateBack();
  QCOMPARE(place(), QString("second:0"));
  m_window->navigateBack();
  QCOMPARE(place(), QString("first:12"));
  m_window->navigateBack();
  QCOMPARE(place(), QString("first:10"));
  m_window->navigateForward();
  m_window->navigateForward();
  m_window->navigateForward();
  QCOMPARE(place(), QString("second:30"));
}

void TestMainWindow::testReopeningAClosedTab() {
  auto *reopen = m_window->findChild<QAction *>("actionReopen_Closed_Tab");
  QVERIFY(reopen && !reopen->isEnabled());
  const QString kept = write("kept.txt", "a\nb\nc\n");
  const QString removed = write("removed.txt", "x\n");
  m_window->openFileAndAddToNewTab(kept);
  QVERIFY(m_window->goToLocation({}, 2, 1));
  m_window->closeCurrentTab();
  m_window->openFileAndAddToNewTab(removed);
  m_window->closeCurrentTab();
  QVERIFY(QFile::remove(removed));

  QVERIFY(reopen->isEnabled());
  reopen->trigger();
  QCOMPARE(m_window->activeEditorFilePath(), kept);
  QCOMPARE(editor()->textCursor().blockNumber(), 2);
  QCOMPARE(editor()->textCursor().positionInBlock(), 1);
  QVERIFY(!reopen->isEnabled());
}

void TestMainWindow::testExplorerCanBeHidden() {
  m_window->show();
  m_window->openFileAndAddToNewTab(write("one.txt", "1"));
  auto *toggle = m_window->findChild<QAction *>("actionToggle_Explorer");
  auto *tabs = m_window->currentTabWidget();
  const auto explorer = [tabs]() {
    return tabs->getCurrentPage()->getTreeView();
  };
  const auto restore =
      qScopeGuard([this]() { m_window->setExplorerVisible(true); });
  QVERIFY(toggle->isEnabled() && toggle->isChecked());
  // The first layout of a new window waits for the event loop.
  QTRY_VERIFY(explorer()->isVisible());
  toggle->trigger();
  QVERIFY(!explorer()->isVisible() && !toggle->isChecked());
  m_window->openFileAndAddToNewTab(write("two.txt", "2"));
  QVERIFY(!explorer()->isVisible());

  MainWindow second;
  QVERIFY(!second.isExplorerVisible());
  toggle->trigger();
  QVERIFY(explorer()->isVisible());
}

void TestMainWindow::testBreadcrumbFolderIsRevealed() {
  QVERIFY(QDir(m_dir->path()).mkpath("src/deep"));
  m_window->openFileAndAddToNewTab(write("src/deep/x.txt", "x"));
  QPushButton *folder = nullptr;
  for (auto *button : m_window->breadcrumbWidget->findChildren<QPushButton *>())
    if (!button->isHidden() && button->text() == "src")
      folder = button;
  QVERIFY(folder);
  folder->click();
  auto *tree = m_window->currentTabWidget()->getCurrentPage()->getTreeView();
  QCOMPARE(tree->currentIndex().data().toString(), QString("src"));

  // A folder that only starts with the project's name is not part of it.
  BreadcrumbWidget crumbs;
  QSignalSpy clicked(&crumbs, &BreadcrumbWidget::pathSegmentClicked);
  crumbs.setProjectRoot("/work/app");
  crumbs.setFilePath("/work/app-old/a&b.txt");
  const auto buttons = crumbs.findChildren<QPushButton *>();
  QCOMPARE(buttons.size(), 3);
  QCOMPARE(buttons.last()->text(), QString("a&&b.txt"));
  buttons.at(1)->click();
  QCOMPARE(clicked.takeFirst().first().toString(), QString("/work/app-old"));
}

void TestMainWindow::testToggleBringsACoveredPanelForward() {
  m_window->show();
  m_window->showTerminalPanel();
  m_window->showProblemsPanel();
  auto *terminal = m_window->m_terminalDock;
  QTRY_VERIFY(DockUtils::isInFront(m_window->m_problemsDock));
  QTRY_VERIFY(!DockUtils::isInFront(terminal));
  QVERIFY(terminal->isVisible());

  auto *toggle = m_window->findChild<QAction *>("actionToggle_Terminal");
  toggle->trigger();
  QTRY_VERIFY(DockUtils::isInFront(terminal));
  toggle->trigger();
  QVERIFY(!terminal->isVisible());
  m_window->m_problemsDock->hide();
}

void TestMainWindow::testProblemsPanelSurvivesARestart() {
  m_window->showProblemsPanel();
  QVERIFY(m_window->m_problemsDock->isVisible());
  m_window->saveSettings();
  {
    MainWindow second;
    QVERIFY(second.m_problemsDock && second.m_problemsDock->isVisible());
  }
  m_window->m_problemsDock->hide();
  m_window->saveSettings();
}

void TestMainWindow::testSortingLinesKeepsThemWhole() {
  m_window->openFileAndAddToNewTab(write("sort.txt", "pear\nfig\napple\n"));
  editor()->sortLinesAscending();
  QCOMPARE(editor()->toPlainText(), QString("apple\nfig\npear\n"));

  // From the middle of the first line to the middle of the second.
  QTextCursor cursor = editor()->textCursor();
  cursor.setPosition(2);
  cursor.setPosition(7, QTextCursor::KeepAnchor);
  editor()->setTextCursor(cursor);
  editor()->sortLinesDescending();
  QCOMPARE(editor()->toPlainText(), QString("fig\napple\npear\n"));
}

void TestMainWindow::testCommentingKeepsTheCaretInPlace() {
  m_window->openFileAndAddToNewTab(write("c.cpp", "  int value = 1;\n"));
  QTextCursor cursor = editor()->textCursor();
  cursor.setPosition(6);
  editor()->setTextCursor(cursor);
  editor()->toggleLineComment();
  QCOMPARE(editor()->toPlainText(), QString("  // int value = 1;\n"));
  QCOMPARE(editor()->textCursor().position(), 9);
  editor()->toggleLineComment();
  QCOMPARE(editor()->toPlainText(), QString("  int value = 1;\n"));
  QCOMPARE(editor()->textCursor().position(), 6);
}

void TestMainWindow::testApostrophesDoNotStopBracketPairing() {
  const auto typed = [this](const QString &name, const QString &before) {
    m_window->openFileAndAddToNewTab(write(name, before.toUtf8()));
    editor()->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor(), "(");
    return editor()->toPlainText().mid(before.size());
  };
  QCOMPARE(typed("a.cpp", "int n = 10'000;\nf"), QString("()"));
  QCOMPARE(typed("b.cpp", "#error don't\nf"), QString("()"));
  QCOMPARE(typed("c.rs", "fn f<'a>(x: &'a str) {}\nf"), QString("()"));
  QCOMPARE(typed("d.py", "s = 'open\nf"), QString("()"));
  // Still inside a string.
  QCOMPARE(typed("e.cpp", "s = \"text"), QString("("));
  QCOMPARE(typed("f.py", "s = b'text"), QString("("));
  QCOMPARE(typed("g.js", "s = `one\ntwo"), QString("("));
}

void TestMainWindow::testLineSeparatorsSurviveASave() {
  const QByteArray text = "one\xE2\x80\xA8still one\ntwo\n";
  const QString path = write("separator.txt", text);
  m_window->openFileAndAddToNewTab(path);
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("three\n");
  QVERIFY(m_window->save(path, true));
  QCOMPARE(read(path), text + "three\n");
}

void TestMainWindow::testEveryCaretMovesAndPastes() {
  m_window->openFileAndAddToNewTab(write("multi.txt", "one\ntwo\nsix\n"));
  editor()->moveCursor(QTextCursor::Start);
  editor()->addCursorBelow();
  editor()->addCursorBelow();
  QTest::keyClick(editor(), Qt::Key_End);
  QTest::keyClicks(editor(), ";");
  QCOMPARE(editor()->toPlainText(), QString("one;\ntwo;\nsix;\n"));

  QTest::keyClick(editor(), Qt::Key_Home, Qt::ShiftModifier);
  QTest::keySequence(editor(), QKeySequence::Cut);
  QCOMPARE(editor()->toPlainText(), QString("\n\n\n"));
  QCOMPARE(QApplication::clipboard()->text(), QString("one;\ntwo;\nsix;"));
  QTest::keySequence(editor(), QKeySequence::Paste);
  QCOMPARE(editor()->toPlainText(), QString("one;\ntwo;\nsix;\n"));

  // Selections of the other carets stay visible after the delayed refresh.
  QTest::keyClick(editor(), Qt::Key_Home, Qt::ShiftModifier);
  QTest::qWait(60);
  int selected = 0;
  for (const auto &selection : editor()->extraSelections())
    selected += selection.cursor.selectedText().size() == 4;
  QCOMPARE(selected, 2);

  QTest::keyClick(editor(), Qt::Key_PageDown);
  QCOMPARE(editor()->cursorCount(), 1);
}

void TestMainWindow::testEnterOnAFoldedLineShowsItsBody() {
  m_window->openFileAndAddToNewTab(
      write("split.cpp", "int main() {\n  a();\n  b();\n}\nint x;\n"));
  editor()->foldAll();
  QVERIFY(!editor()->document()->findBlockByNumber(1).isVisible());
  editor()->moveCursor(QTextCursor::EndOfBlock);
  QTest::keyClick(editor(), Qt::Key_Return);
  QCoreApplication::processEvents();
  for (QTextBlock block = editor()->document()->begin(); block.isValid();
       block = block.next())
    QVERIFY2(block.isVisible(), qPrintable(block.text()));
}

void TestMainWindow::testAutosaveLeavesTheLineBeingTyped() {
  auto &settings = SettingsManager::instance();
  const QVariant before = settings.getValue("trimTrailingWhitespace", false);
  settings.setValue("trimTrailingWhitespace", true);
  const auto restore = qScopeGuard(
      [&]() { settings.setValue("trimTrailingWhitespace", before); });
  const QString path = write("typing.txt", "");
  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("word ");
  QVERIFY(m_window->save(path, true));
  QCOMPARE(editor()->toPlainText(), QString("word "));
  QVERIFY(m_window->save(path, false));
  QCOMPARE(read(path), QByteArray("word"));
}

void TestMainWindow::testUntitledTabKeepsItsLanguage() {
  m_window->currentTabWidget()->addNewTab();
  TextArea *untitled = editor();
  untitled->insertPlainText("x = 1"); // an empty tab would be reused
  m_window->applyLanguageOverride("python");
  const QString language = untitled->language();
  m_window->openFileAndAddToNewTab(write("other.txt", "x"));
  auto *tabs = m_window->currentTabWidget();
  for (int i = 0; i < tabs->count() - 1; ++i) {
    tabs->setCurrentIndex(i);
    if (editor() == untitled)
      break;
  }
  QCOMPARE(editor(), untitled);
  QCOMPARE(untitled->language(), language);
  QVERIFY(language != QLatin1String("plaintext"));
}

void TestMainWindow::testBreakpointsStayOnTheirCode() {
  auto &breakpoints = BreakpointManager::instance();
  const QString path = write("code.cpp", "a\nb\nc\nd\ne\n");
  m_window->openFileAndAddToNewTab(path);
  Breakpoint breakpoint;
  breakpoint.filePath = path;
  breakpoint.line = 3;
  breakpoints.addBreakpoint(breakpoint);
  const auto clear =
      qScopeGuard([&]() { BreakpointManager::instance().clearAll(); });

  QTextCursor cursor(editor()->document());
  cursor.insertText("one\ntwo\n");
  QVERIFY(breakpoints.hasBreakpoint(path, 5));
  editor()->undo();
  QVERIFY(breakpoints.hasBreakpoint(path, 3));
  // Enter at the end of the line leaves it where it is.
  cursor.setPosition(5);
  cursor.insertText("\n");
  QVERIFY(breakpoints.hasBreakpoint(path, 3));
  editor()->undo();
  // A newline before its text takes it along.
  cursor.setPosition(4);
  cursor.insertText("\n");
  QVERIFY(breakpoints.hasBreakpoint(path, 4));

  QVERIFY(m_window->save(path, false));
  const QString renamed = m_dir->filePath("renamed.cpp");
  QVERIFY(QFile::rename(path, renamed));
  m_window->retargetOpenPaths(path, renamed);
  QVERIFY(breakpoints.hasBreakpoint(renamed, 4));
}

void TestMainWindow::testBracketKeysIndentLines() {
  m_window->openFileAndAddToNewTab(write("a.cpp", "one\n\ntwo\n"));
  auto *editor = m_window->getCurrentTextArea();
  QVERIFY(editor);
  const auto text = [editor]() { return editor->toPlainText(); };
  auto cursor = editor->textCursor();
  cursor.setPosition(2);
  editor->setTextCursor(cursor);
  QTest::keyClick(editor, Qt::Key_BracketRight, Qt::ControlModifier);
  QCOMPARE(text(), QString("    one\n\ntwo\n"));
  QCOMPARE(editor->textCursor().positionInBlock(), 6);
  QTest::keyClick(editor, Qt::Key_BracketLeft, Qt::ControlModifier);
  QCOMPARE(text(), QString("one\n\ntwo\n"));
  QCOMPARE(editor->textCursor().positionInBlock(), 2);
  QTest::keyClick(editor, Qt::Key_BracketLeft, Qt::ControlModifier);
  QCOMPARE(text(), QString("one\n\ntwo\n"));

  editor->selectAll();
  QTest::keyClick(editor, Qt::Key_BracketRight, Qt::ControlModifier);
  QVERIFY(text().startsWith("    one\n") && text().contains("\n    two"));
}

void TestMainWindow::testVimSetupOpensLightpadVimrc() {
  const QString path = VimMode::defaultVimrcPath();
  const QByteArray before = read(path);
  m_window->showVimSetup();
  auto *link = m_window->findChild<QLabel *>("editLightpadVimrc");
  QVERIFY(link);
  emit link->linkActivated("vimrc");
  QTRY_COMPARE(m_window->activeEditorFilePath(), path);
  auto *area = editor();
  QVERIFY(area);
  area->insertPlainText("nnoremap <leader>n :Nvim<CR>");
  emit link->linkActivated("vimrc");
  QCoreApplication::processEvents();
  QCOMPARE(editor(), area);
  QCOMPARE(read(path), before);
}

void TestMainWindow::testVimPreviewCommands() {
  m_window->openFileAndAddToNewTab(write("README.md", "# Chapter\n"));
  const bool wasEnabled = editor()->isVimModeEnabled();
  if (!wasEnabled)
    m_window->on_actionToggle_Vim_Mode_triggered();
  const auto restore = qScopeGuard([&]() {
    if (!wasEnabled)
      m_window->on_actionToggle_Vim_Mode_triggered();
  });
  QVERIFY(editor()->vimMode());
  editor()->vimMode()->feedKeys(":MarkdownPreview<CR>");
  QTRY_VERIFY(m_window->m_markdownPreviewDock);
  m_window->openFileAndAddToNewTab(write("chapter.tex", "Chapter\n"));
  QVERIFY(editor()->vimMode());
  editor()->vimMode()->feedKeys(":LatexBuild<CR>");
  QTRY_VERIFY(m_window->m_latexPreviewDock);
}

void TestMainWindow::testLatexBuildPanelOpens() {
  auto *action = m_window->findChild<QAction *>("actionLaTeX_Build");
  QVERIFY(action);
  m_window->openFileAndAddToNewTab(write("a.txt", "x"));
  action->trigger();
  QVERIFY(!m_window->m_latexPreviewDock);

  const QString main =
      write("main.tex", "\\documentclass{article}\n\\input{one}\n");
  m_window->openFileAndAddToNewTab(write("one.tex", "One\n"));
  action->trigger();
  QVERIFY(m_window->m_latexPreviewDock);
  QCOMPARE(m_window->m_latexPreviewPanel->filePath(), main);

  // A build uses what is in the editor.
  m_window->getCurrentTextArea()->insertPlainText("New ");
  emit m_window->m_latexPreviewPanel->aboutToBuild(m_dir->path());
  QFile chapter(m_dir->filePath("one.tex"));
  QVERIFY(chapter.open(QIODevice::ReadOnly));
  QCOMPARE(chapter.readAll(), QByteArray("New One\n"));
  m_window->m_latexPreviewDock->hide();
}

#ifdef HAVE_PDF_SUPPORT
void TestMainWindow::testLatexSyncFromChapterToPdfAndBack() {
  if (qgetenv("LIGHTPAD_TEST_TEX") != "1")
    QSKIP("Set LIGHTPAD_TEST_TEX=1 to run real TeX builds");
  m_window->resize(800, 600);
  write("book.tex", "\\documentclass{article}\n\\begin{document}\n"
                    "First page.\\newpage\n\\input{part}\n\\end{document}\n");
  const auto chapter = write("part.tex", "% !TeX root = book.tex\n"
                                         "\\noindent A second page.\\par\n");
  m_window->openFileAndAddToNewTab(chapter);
  m_window->previewLatexDocument();
  auto *panel = m_window->m_latexPreviewPanel;
  QVERIFY(panel);
  QSignalSpy finished(panel, &LatexPreviewPanel::buildFinished);
  panel->build();
  QVERIFY(!finished.isEmpty() || finished.wait(60000));
  QVERIFY2(finished.first().first().toBool(),
           qPrintable(panel->findChild<QTextBrowser *>()->toPlainText()));
  auto *sync = panel->findChild<QAction *>("latexSync");
  QVERIFY(sync && sync->isEnabled());
  editor()->moveCursor(QTextCursor::End);
  editor()->moveCursor(QTextCursor::PreviousBlock);
  sync->trigger();
  QTRY_VERIFY(!editor());
  auto *view =
      m_window->currentTabWidget()->getCurrentPage()->findChild<QPdfView *>();
  QVERIFY(view);
  QTRY_COMPARE(view->pageNavigator()->currentPage(), 1);
  sync->trigger();
  QTRY_VERIFY(editor());
  QCOMPARE(m_window->currentTabWidget()->getCurrentPage()->getFilePath(),
           chapter);
  QCOMPARE(editor()->textCursor().blockNumber(), 1);
}
#endif

void TestMainWindow::testBackPassesPlacesThatAreGone() {
  const QByteArray text = QByteArray("line\n").repeated(200);
  const QString first = write("first.txt", text);
  const QString gone = write("gone.txt", text);
  const QString shorter = write("shorter.txt", text);
  const QString last = write("last.txt", text);
  m_window->openFileAndAddToNewTab(first);
  QVERIFY(m_window->goToLocation({}, 20, 0));
  m_window->openFileAndAddToNewTab(gone);
  QVERIFY(m_window->goToLocation({}, 30, 0));
  m_window->openFileAndAddToNewTab(shorter);
  QVERIFY(m_window->goToLocation({}, 150, 0));
  m_window->openFileAndAddToNewTab(last);
  QVERIFY(m_window->goToLocation({}, 40, 0));
  m_window->closeTabPage(gone);
  QVERIFY(QFile::remove(gone));
  write("shorter.txt", QByteArray("line\n").repeated(60));
  QVERIFY(m_window->reloadOpenFileFromDisk(shorter));

  int steps = 0;
  while (m_window->navigationHistory->canGoBack() && ++steps < 20)
    m_window->navigateBack();
  QVERIFY2(steps < 20, "Back never arrives");
  QCOMPARE(m_window->activeEditorFilePath(), first);
}

void TestMainWindow::testCuttingWithSeveralCaretsCopiesFirst() {
  editor()->setPlainText("\nabc\nxyz");
  QApplication::clipboard()->setText("old");
  QTest::keyClick(editor(), Qt::Key_Down,
                  Qt::ControlModifier | Qt::AltModifier);
  QTest::keyClick(editor(), Qt::Key_End, Qt::ShiftModifier);
  QTest::keyClick(editor(), Qt::Key_C, Qt::ControlModifier);
  QCOMPARE(QApplication::clipboard()->text(), QString("abc"));
  QApplication::clipboard()->setText("old");
  QTest::keyClick(editor(), Qt::Key_X, Qt::ControlModifier);
  QCOMPARE(editor()->toPlainText(), QString("\n\nxyz"));
  QCOMPARE(QApplication::clipboard()->text(), QString("abc"));
  // Nothing is selected any more.
  QTest::keyClick(editor(), Qt::Key_C, Qt::ControlModifier);
  QCOMPARE(QApplication::clipboard()->text(), QString("abc"));
}

void TestMainWindow::testDiscardedEditsDoNotMoveBreakpoints() {
  BreakpointManager &manager = BreakpointManager::instance();
  const QString path = write("bp.cpp", QByteArray("int a;\n").repeated(20));
  const auto line = [&]() {
    const auto all = manager.breakpointsForFile(path);
    return all.size() == 1 ? all.first().line : -1;
  };
  Breakpoint breakpoint;
  breakpoint.filePath = path;
  breakpoint.line = 10;
  manager.addBreakpoint(breakpoint);

  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("\n\n\n");
  QCOMPARE(line(), 13);
  auto *tabs = m_window->currentTabWidget();
  answerNextPrompt(ThemedMessageBox::No);
  QVERIFY(tabs->requestCloseTab(tabs->currentIndex()));
  QCOMPARE(line(), 10);

  m_window->openFileAndAddToNewTab(path);
  editor()->insertPlainText("\n\n");
  QVERIFY(m_window->save(path));
  QCOMPARE(line(), 12);
  editor()->insertPlainText("\n");
  QCOMPARE(line(), 13);
  QVERIFY(m_window->reloadOpenFileFromDisk(path, editor()));
  QCOMPARE(line(), 12);
  manager.clearFile(path);
}

void TestMainWindow::testPanelsKeepTheirTabsAndHeight() {
  // The first window saves a layout without the terminal and the problems.
  SettingsManager::instance().setValue("mainWindowDockState", "");
  for (const char *key : {"showTerminalDock", "showProblemsDock",
                          "showTestDock", "showDebugDock", "showDatabaseDock"})
    SettingsManager::instance().setValue(key, false);
  SettingsManager::instance().saveSettings();
  QScopedPointer<MainWindow> window(new MainWindow);
  window->saveSettings();
  window.reset(new MainWindow);
  // Until then, the window puts back the layout it was closed with.
  QTRY_VERIFY(window->m_panelSizes.isEmpty());
  window->showTerminalPanel();
  window->showProblemsPanel();
  QVERIFY(window->tabifiedDockWidgets(window->m_terminalDock)
              .contains(window->m_problemsDock));
  window->m_terminalDock->raise();
  QTRY_VERIFY(DockUtils::isInFront(window->m_terminalDock));
  const int before = window->m_terminalDock->height();
  window->resizeDocks({window->m_terminalDock}, {before + 100}, Qt::Vertical);
  QTRY_VERIFY(window->m_terminalDock->height() > before + 30);
  const int height = window->m_terminalDock->height();
  window->saveSettings();

  window.reset(new MainWindow);
  QTRY_VERIFY(DockUtils::isInFront(window->m_terminalDock));
  QVERIFY(window->tabifiedDockWidgets(window->m_terminalDock)
              .contains(window->m_problemsDock));
  QTRY_VERIFY(window->m_panelSizes.isEmpty());
  QCOMPARE(window->m_terminalDock->height(), height);
  window->m_terminalDock->hide();
  window->m_problemsDock->hide();
  window->saveSettings();
}

void TestMainWindow::testPreviewOpensBesideSourceControl() {
  QScopedPointer<MainWindow> window(new MainWindow);
  window->ensureSourceControlPanel();
  window->revealRightDock(window->sourceControlDock, 340);
  window->openFileAndAddToNewTab(write("README.md", "# Title\n"));
  window->on_actionPreview_Markdown_triggered();
  QDockWidget *preview = window->m_markdownPreviewDock;
  QVERIFY(preview);
  QVERIFY(
      window->tabifiedDockWidgets(window->sourceControlDock).contains(preview));
  QTRY_VERIFY(DockUtils::isInFront(preview));
  QVERIFY2(preview->height() > window->height() / 2,
           qPrintable(QString::number(preview->height())));
  preview->hide();
  window->saveSettings();
}

void TestMainWindow::testFirstStartUsesTheDefaults() {
  SettingsManager &manager = SettingsManager::instance();
  const QString editorSettings = m_window->textAreaSettingsPath();
  const QString theme = ThemeEngine::instance().activeThemeSource().name;
  const auto restore = qScopeGuard([&]() {
    ThemeEngine::instance().setActiveTheme(theme);
    manager.resetToDefaults();
    manager.saveSettings();
  });
  // Away from any settings.json that would be taken over.
  QVERIFY(QDir::setCurrent(m_dir->path()));
  ThemeEngine::instance().setActiveTheme(QStringLiteral("Hacker Dark"));
  QFile::remove(editorSettings);
  QFile::remove(manager.getSettingsFilePath());

  MainWindow window;
  QVERIFY(window.sourceControlDock);
  QTRY_VERIFY(window.sourceControlDock->isVisible());
  QCOMPARE(window.settings.tabWidth, defaultTabWidth);
  QCOMPARE(ThemeEngine::instance().activeThemeSource().name,
           QString("Hacker Dark"));
}

QTEST_MAIN(TestMainWindow)
#include "test_mainwindow.moc"
