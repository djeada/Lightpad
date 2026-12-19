#include "completion/completionengine.h"
#include "core/autosavemanager.h"
#include "core/editor/documenttext.h"
#include "core/editor/multicursor.h"
#include "core/lightpadpage.h"
#include "core/lightpadtabwidget.h"
#include "core/textarea.h"
#include "settings/settingsmanager.h"
#include "theme/themeengine.h"
#include "ui/dialogs/shortcuts.h"
#include "ui/dialogs/themedmessagebox.h"
#include "ui/mainwindow.h"
#include "ui/panels/problemspanel.h"
#include "ui/panels/spliteditorcontainer.h"

#include <QAction>
#include <QDateTime>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

// What happens to the user's files when the real window opens, saves, renames
// and splits them.
class TestMainWindow : public QObject {
  Q_OBJECT

private slots:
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
  void testSaveAllWritesDirtyEditorsAcrossGroups();
  void testCancelledSaveStopsLaunch();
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
  void testRevisionTabIsVisible();
  void testEditorPreferencesReachNewTabs();
  void testMultiCursorMatchesWholeCaseSensitiveWords();
  void testThemeReachesEveryWindow();
  void testEditedThemeSurvivesARestart();
  void testShortcutsComeFromTheMenus();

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

QTEST_MAIN(TestMainWindow)
#include "test_mainwindow.moc"
