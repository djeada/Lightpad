#include "core/editor/documenttext.h"
#include "core/textarea.h"
#include "language/editorintelligence.h"
#include "language/languagefeaturemanager.h"
#include "settings/settingsmanager.h"
#include "syntax/cppsyntaxplugin.h"
#include "syntax/syntaxpluginregistry.h"
#include "ui/dialogs/referencesdialog.h"
#include "ui/hierarchypanel.h"
#include "ui/mainwindow.h"

#include <QDockWidget>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

// What a language server knows, in the real window, with the scripted server
// in fakelspserver_main.cpp.
//
// Named like the class in test_mainwindow.cpp, which the window befriends.
class TestMainWindow : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void init();
  void cleanup();

  void testIncrementalChanges_data();
  void testIncrementalChanges();
  void testServerFollowsTyping();
  void testColoursAndMarks();
  void testInferredTypes();
  void testParameterHints();
  void testReferences();
  void testHierarchyActions();
  void testUnsupportedHierarchies();
  void testQuickFixes();
  void testWorkspaceEdits();
  void testActionsWithoutServer();
  void testServerSaysWhyItStopped();
  void testSignatureHtml();
  void testDecodeTokens();

private:
  void start(const QStringList &arguments = {"--full"});
  QString log() const {
    QFile file(m_dir->filePath("log"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll())
                                          : QString();
  }
  TextArea *editor() { return m_window->getCurrentTextArea(); }
  static QColor colorAt(TextArea *editor, int line, int column) {
    for (const auto &range :
         editor->document()->findBlockByNumber(line).layout()->formats())
      if (column >= range.start && column < range.start + range.length)
        return range.format.foreground().color();
    return {};
  }
  void chooseAction(const QString &title) {
    QMenu *menu = nullptr;
    QTRY_VERIFY((menu = editor()->findChild<QMenu *>()));
    for (QAction *action : menu->actions())
      if (action->text() == title) {
        action->trigger();
        delete menu;
        return;
      }
    QFAIL(qPrintable("no action " + title));
  }

  std::unique_ptr<QTemporaryDir> m_dir;
  std::unique_ptr<MainWindow> m_window;
};

void TestMainWindow::initTestCase() {
  SyntaxPluginRegistry::instance().registerPlugin(
      std::make_unique<CppSyntaxPlugin>());
}

void TestMainWindow::init() {
  // These only call functions.
  static const QSet<QByteArray> plain{"testIncrementalChanges",
                                      "testSignatureHtml", "testDecodeTokens"};
  if (plain.contains(QTest::currentTestFunction()))
    return;
  m_dir = std::make_unique<QTemporaryDir>();
  SettingsManager::instance().loadSettings();
  SettingsManager::instance().setValue("openTabs", QJsonArray());
  SettingsManager::instance().setValue("lastProjectPath", QString());
  SettingsManager::instance().saveSettings();
  m_window = std::make_unique<MainWindow>();
  m_window->resize(1200, 800);
  m_window->show();
  QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
}

void TestMainWindow::cleanup() {
  if (!m_window)
    return;
  for (TextArea *area : m_window->findChildren<TextArea *>())
    area->document()->setModified(false);
  m_window.reset();
}

void TestMainWindow::start(const QStringList &arguments) {
  DiagnosticsServerConfig config;
  config.languageId = "cpp";
  config.command = FAKE_LSP_SERVER_PATH;
  config.arguments = QStringList{"--log", m_dir->filePath("log")} + arguments;
  m_window->m_languageFeatureManager->setServerConfig(config);
  QFile file(m_dir->filePath("a.cpp"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("call(count, other);\ncount;\n\n");
  file.close();
  m_window->setProjectRootPath(m_dir->path());
  m_window->openFileAndAddToNewTab(file.fileName());
  editor()->setFocus();
}

void TestMainWindow::testIncrementalChanges_data() {
  QTest::addColumn<QString>("before");
  QTest::addColumn<QString>("after");
  QTest::newRow("same") << "a\nb" << "a\nb";
  QTest::newRow("insert") << "a\nbd\n"
                          << "a\nbcd\n";
  QTest::newRow("append") << "a" << "a\nb";
  QTest::newRow("empty") << "a\nb\n"
                         << "";
  QTest::newRow("from empty") << "" << "a\nb\n";
  QTest::newRow("join") << "a\nb\nc" << "abc";
  QTest::newRow("repeat") << "aa\naa\naa" << "aa\naa";
  QTest::newRow("repeat more") << "xx" << "xxxx";
  // These two share one half of a surrogate pair.
  QTest::newRow("emoji") << QString::fromUtf8("a\U0001F600b")
                         << QString::fromUtf8("a\U0001F601b");
  QTest::newRow("emoji tail")
      << QString::fromUtf8("a\U0001F600b") << QString::fromUtf8("a\U0002F600b");
}

void TestMainWindow::testIncrementalChanges() {
  QFETCH(QString, before);
  QFETCH(QString, after);
  const QJsonObject change = LspClient::contentChange(before, after);
  const LspRange range = LspRange::fromJson(change["range"].toObject());
  const auto offset = [&before](const LspPosition &position) {
    int at = 0;
    for (int line = 0; line < position.line; ++line)
      at = int(before.indexOf('\n', at)) + 1;
    return at + position.character;
  };
  const int start = offset(range.start);
  const int end = offset(range.end);
  QVERIFY(start <= end && end <= before.size());
  QVERIFY(start == before.size() || !before[start].isLowSurrogate());
  QVERIFY(end == before.size() || !before[end].isLowSurrogate());
  QCOMPARE(before.left(start) + change["text"].toString() + before.mid(end),
           after);
}

void TestMainWindow::testServerFollowsTyping() {
  start();
  QTRY_VERIFY(log().contains("didOpen"));
  QTest::keyClicks(editor(), "int x;");
  QTest::keyClick(editor(), Qt::Key_Return);
  QTextCursor cursor(editor()->document());
  cursor.movePosition(QTextCursor::End);
  cursor.insertText("tail\nend");
  // The server reports the text it has after each change.
  QTRY_VERIFY(log().contains(documentText(editor()->document())));
  QVERIFY(log().contains("incremental"));
}

void TestMainWindow::testColoursAndMarks() {
  QSignalSpy messages(m_window->m_languageFeatureManager,
                      &LanguageFeatureManager::serverMessage);
  start();
  const Theme theme = m_window->getTheme();
  QTRY_COMPARE(colorAt(editor(), 0, 5), theme.keywordFormat_2);
  QCOMPARE(colorAt(editor(), 0, 12), theme.constantFormat);
  QCOMPARE(messages.count(), 1); // Not the one that is only information.
  QCOMPARE(messages.first().at(1).toString(), QString("m1"));
  // New colours must not make a completion or another answer look outdated.
  const int version = editor()->textVersion();
  editor()->setSemanticTokens({});
  QVERIFY(colorAt(editor(), 0, 5) != theme.keywordFormat_2);
  QCOMPARE(editor()->textVersion(), version);
  const auto marks = [this]() {
    int count = 0;
    for (const auto &selection : editor()->extraSelections())
      count += selection.cursor.selectedText() == "count";
    return count;
  };
  QTextCursor cursor(editor()->document());
  cursor.setPosition(7);
  editor()->setTextCursor(cursor);
  QTRY_COMPARE(marks(), 2);
  QTest::keyClicks(editor(), "z");
  QTRY_COMPARE(marks(), 0); // The old marks are wrong now.
}

void TestMainWindow::testInferredTypes() {
  start();
  QTRY_COMPARE(editor()->inlayHints(), QStringList{"count: int"});
  m_window->m_editorIntelligence->setInlayHintsEnabled(false);
  QVERIFY(editor()->inlayHints().isEmpty());

  const QMap<int, QString> hints = EditorIntelligence::hintsByLine(
      {{{0, 5}, ": i32", 1},
       {{0, 10}, ": " + QString(200, 'x'), 1},
       {{1, 99}, "-> bool", 1},
       {{2, 0}, "name:", 2},
       {{3, 5}, ": {unknown}", 1}},
      [](int) { return QString("let a = b;"); });
  QCOMPARE(hints.size(), 2);
  QVERIFY(hints[0].startsWith("a: i32, "));
  QVERIFY(hints[0].size() < 80);
  QCOMPARE(hints[1], QString("-> bool"));
}

void TestMainWindow::testParameterHints() {
  start();
  QTRY_VERIFY(log().contains("didOpen"));
  EditorIntelligence *intelligence = m_window->m_editorIntelligence;
  const auto popup = [this]() {
    return editor()->findChild<QLabel *>("signatureHelp");
  };
  QTRY_VERIFY(editor()->hasFocus());
  QTest::keyClicks(editor(), "call(");
  QTRY_VERIFY(popup() && popup()->isVisible());
  QVERIFY(popup()->text().contains("int b</b>"));
  QVERIFY(popup()->text().contains("The second."));
  QTest::keyClick(editor(), Qt::Key_Escape);
  QTRY_VERIFY(!popup());
  intelligence->showSignatureHelp();
  QTRY_VERIFY(popup());
  QTextCursor cursor = editor()->textCursor();
  // Down could stay in the line, if it is wrapped.
  QVERIFY(cursor.movePosition(QTextCursor::NextBlock));
  editor()->setTextCursor(cursor);
  QTRY_VERIFY(!popup());
}

void TestMainWindow::testReferences() {
  start();
  QTRY_VERIFY(log().contains("didOpen"));
  m_window->m_editorIntelligence->findReferences();
  QTRY_VERIFY(m_window->m_referencesDialog &&
              m_window->m_referencesDialog->isVisible());
  auto *tree = m_window->m_referencesDialog->findChild<QTreeWidget *>();
  QCOMPARE(tree->topLevelItemCount(), 1);
  QCOMPARE(tree->topLevelItem(0)->text(0), QString("a.cpp"));
  QCOMPARE(tree->topLevelItem(0)->childCount(), 2);
  QCOMPARE(tree->topLevelItem(0)->child(1)->text(1), QString("count;"));
  auto *search = m_window->m_referencesDialog->findChild<QLineEdit *>();
  search->setText("count;");
  QVERIFY(tree->topLevelItem(0)->child(0)->isHidden());
  QTest::keyClick(search, Qt::Key_Return);
  QVERIFY(!m_window->m_referencesDialog->isVisible());
  QCOMPARE(editor()->textCursor().blockNumber(), 1);
}

void TestMainWindow::testHierarchyActions() {
  auto *calls = m_window->findChild<QAction *>("actionShowCallHierarchy");
  auto *types = m_window->findChild<QAction *>("actionShowTypeHierarchy");
  QVERIFY(calls && types);
  QVERIFY(!calls->isEnabled() && !calls->statusTip().isEmpty());
  start();
  QTRY_VERIFY(calls->isEnabled() && types->isEnabled());
  editor()->insertPlainText("unsaved ");
  auto *original = editor();
  calls->trigger();
  auto *panel = m_window->findChild<HierarchyPanel *>();
  QVERIFY(panel && panel->isVisible());
  auto *tree = panel->findChild<QTreeWidget *>();
  QTRY_VERIFY(panel->exportTree(false).contains("caller"));
  QTest::keyClick(tree, Qt::Key_Down);
  QVERIFY(panel->findChild<QPlainTextEdit *>()->toPlainText().contains("unsaved"));
  QTest::keyClick(tree, Qt::Key_Return);
  QTRY_COMPARE(editor()->textCursor().blockNumber(), 1);
  QCOMPARE(editor(), original);
  editor()->insertPlainText("edited ");
  QTRY_VERIFY(panel->findChild<QLabel *>("hierarchyChanged")->isVisible());
  types->trigger();
  QTRY_VERIFY(panel->exportTree(false).contains("Base"));
  QCOMPARE(m_window->findChildren<HierarchyPanel *>().size(), 1);
  QVERIFY(panel->findChild<QPlainTextEdit *>()->toPlainText().contains("edited"));
  m_window->m_languageFeatureManager->restartServer("cpp");
  QTRY_VERIFY(types->isEnabled());
  panel->findChild<QPushButton *>("hierarchyDirection")->click();
  QTRY_VERIFY(panel->exportTree(false).contains("Derived"));
  m_window->findChild<QDockWidget *>("hierarchyDock")->close();
  QTRY_VERIFY(!m_window->findChild<HierarchyPanel *>());
}

void TestMainWindow::testUnsupportedHierarchies() {
  start({});
  QTRY_VERIFY(log().contains("didOpen"));
  for (const auto *name : {"actionShowCallHierarchy", "actionShowTypeHierarchy"}) {
    auto *action = m_window->findChild<QAction *>(name);
    QVERIFY(action && !action->isEnabled());
    QVERIFY(action->toolTip().contains("does not support"));
  }
}

void TestMainWindow::testQuickFixes() {
  start();
  // The server marks the first line, and wants that mark back.
  QTRY_VERIFY(!editor()->diagnostics().isEmpty());
  EditorIntelligence *intelligence = m_window->m_editorIntelligence;
  intelligence->showCodeActions();
  QMenu *menu = nullptr;
  QTRY_VERIFY((menu = editor()->findChild<QMenu *>()));
  QCOMPARE(menu->actions().first()->text(), QString("Fix"));
  QVERIFY(log().contains("codeAction 1"));
  delete menu;

  // An action without its edit, which the server fills in when asked.
  intelligence->showCodeActions();
  chooseAction("Rewrite");
  QTRY_VERIFY(editor()->toPlainText().startsWith("made(count"));
  editor()->undo();
  QVERIFY(editor()->toPlainText().startsWith("call(count"));

  // A command, whose edit comes as a request from the server.
  QTRY_VERIFY(!editor()->diagnostics().isEmpty());
  intelligence->showCodeActions();
  chooseAction("Run");
  QTRY_VERIFY(editor()->toPlainText().startsWith("made(count"));
  QTRY_VERIFY(log().contains("response 90 {\"applied\":true}"));
}

void TestMainWindow::testWorkspaceEdits() {
  start();
  const QString uri = editor()->getDocumentUri();
  const auto change = [](int line, int column, int endLine, int endColumn,
                         const char *text) {
    return QJsonObject{
        {"range", LspRange{{line, column}, {endLine, endColumn}}.toJson()},
        {"newText", text}};
  };
  QJsonArray changes{QJsonObject{
      {"textDocument", QJsonObject{{"uri", uri}}},
      {"edits", QJsonArray{change(0, 0, 0, 0, "a;"), change(0, 0, 0, 0, "b;"),
                           change(1, 0, 4, 0, "end")}}}};
  const auto apply = [&]() {
    return m_window->applyWorkspaceEdit(
        LspClient::parseWorkspaceEdit({{"documentChanges", changes}}));
  };
  QCOMPARE(apply(), 3);
  QCOMPARE(editor()->toPlainText(), QString("a;b;call(count, other);\nend"));
  // Moving code to a new file must not only remove it here.
  changes.prepend(QJsonObject{{"kind", "create"}, {"uri", uri + "x"}});
  QCOMPARE(apply(), 0);
  QCOMPARE(editor()->toPlainText(), QString("a;b;call(count, other);\nend"));
}

void TestMainWindow::testActionsWithoutServer() {
  EditorIntelligence *intelligence = m_window->m_editorIntelligence;
  intelligence->refresh();
  intelligence->findReferences();
  intelligence->showCodeActions();
  intelligence->showSignatureHelp();
  QVERIFY(!m_window->m_referencesDialog);
}

void TestMainWindow::testServerSaysWhyItStopped() {
  start({"--fail",
         "error: Unknown binary 'rust-analyzer' in official toolchain 's'."});
  QTRY_VERIFY(
      m_window->m_languageFeatureManager->lastServerError("cpp").contains(
          "rustup component add rust-analyzer"));
}

void TestMainWindow::testSignatureHtml() {
  LspSignatureHelp help;
  QCOMPARE(EditorIntelligence::signatureHtml(help, Qt::red, Qt::gray),
           QString());
  LspSignatureInfo signature;
  signature.label = "f(T a, T a<b>)";
  signature.parameters = {{"T a", {}}, {"T a", {}}};
  signature.activeParameter = 1;
  help.signatures = {signature, signature};
  help.activeSignature = 7;
  const QString html =
      EditorIntelligence::signatureHtml(help, Qt::red, Qt::gray);
  QVERIFY(html.contains("2/2"));
  QVERIFY(html.contains("f(T a, <b")); // The second one is marked.
  QVERIFY(html.contains("&lt;b&gt;"));
}

void TestMainWindow::testDecodeTokens() {
  const LspSemanticLegend legend{{"keyword", "function", "variable"},
                                 {"definition", "readonly", "globalScope"}};
  const auto tokens = EditorIntelligence::decodeSemanticTokens(
      {0, 2, 3, 0, 0, 0, 4, 5, 1, 1, 2,  1, 3,
       2, 6, 0, 9, 1, 2, 2, 0, 1, 1, 77, 0, 5},
      legend);
  QCOMPARE(tokens.size(), 3); // Keywords and unknown types are left alone.
  QCOMPARE(tokens[0].start, 6);
  QCOMPARE(tokens[0].kind, SyntaxTokenKind::FunctionDefinition);
  QCOMPARE(tokens[1].line, 2);
  QCOMPARE(tokens[1].start, 1);
  QCOMPARE(tokens[1].kind, SyntaxTokenKind::Constant);
  QCOMPARE(tokens[2].kind, SyntaxTokenKind::Identifier);
}

QTEST_MAIN(TestMainWindow)
#include "test_editorintelligence.moc"
