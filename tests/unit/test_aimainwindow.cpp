#include "ai/aidatabase.h"
#include "ai/aidebugcontext.h"
#include "ai/aighosttext.h"
#include "ai/aitransport.h"
#include "core/editor/documenttext.h"
#include "core/lightpadtabwidget.h"
#include "core/textarea.h"
#include "fakeaiserver.h"
#include "settings/settingsmanager.h"
#include "test_templates/testconfiguration.h"
#include "ui/ai/aidialogs.h"
#include "ui/ai/aipanel.h"
#include "ui/ai/aisettingspage.h"
#include "ui/ai/aisetupdialogs.h"
#include "ui/dialogs/themedmessagebox.h"
#include "ui/mainwindow.h"
#include "ui/widgets/hacker/hackerstyle.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDockWidget>
#include <QMenu>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QToolButton>
#include <QtTest>

// The assistant in the real window, with a scripted model server on the
// loopback interface. No test here needs a network or a model.
//
// Named like the class in test_mainwindow.cpp, which the window befriends.
class TestMainWindow : public QObject {
  Q_OBJECT

private slots:
  void initTestCase() { QApplication::setStyle(new HackerStyle); }
  void init();
  void cleanup();

  void testNothingHappensUntilAsked();
  void testWholeWorkflow();
  void testSetupFindsServerAndSaves();
  void testSetupWithoutServer();
  void testCancelAndSlowServer();
  void testBrokenTransportAndMissingModel();
  void testMessageStaysWithoutModel();
  void testStaleBufferIsNotOverwritten();
  void testUnsavedBufferStaysUnsaved();
  void testRestrictedPathsAreRefused();
  void testInlineEdit();
  void testInlineEditOfSymbol();
  void testInlineEditRefusesStaleText();
  void testInlineEditRefusesSecretFiles();
  void testChatNeverWrites();
  void testChatFindsFilesItself();
  void testModeListShowsWholeNames();
  void testLeftAlone();
  void testSqlDraftDoesNotRun();
  void testReviewCanLeaveFilesOut();
  void testProjectSwitchClosesChat();
  void testHistoryAndRetention();
  void testSettingsPage();
  void testAutoApproveInPanel();
  void testSwitchModel();
  void testTokenTotals();
  void testSuggestionInEditor();
  void testDebugPreview();
  void testClosingWhileAnswering();
  void testUiStaysResponsive();

private:
  QString write(const QString &name, const QByteArray &data) {
    const QString path = m_root + '/' + name;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size()
               ? path
               : QString();
  }
  QByteArray read(const QString &name) {
    QFile file(m_root + '/' + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : "<missing>";
  }
  TextArea *editor() { return m_window->getCurrentTextArea(); }
  AiPanel *panel() {
    m_window->ensureAiPanel();
    return m_window->aiPanel;
  }
  template <typename T> T *part(const char *name) {
    T *widget = panel()->findChild<T *>(name);
    if (!widget)
      qFatal("no widget %s", name);
    return widget;
  }
  void useServer(const QString &model = "m") {
    AiSettings settings;
    // Most tests here are about what the user is asked.
    settings.autoApprove = AiSettings::AutoApprove::Nothing;
    AiConnection connection;
    connection.id = "c";
    connection.name = "Local";
    connection.provider = "ollama";
    connection.url = m_server->url();
    settings.connections = {connection};
    for (AiTask task : AiTasks::all())
      settings.tasks[task] = {"c", model};
    settings.completionDebounceMs = 100;
    AiService::instance().setSettings(settings);
  }
  void say(const QString &text) {
    part<QPlainTextEdit>("aiInput")->setPlainText(text);
    part<QPushButton>("aiSend")->click();
  }
  bool idle() { return !panel()->conversation().isBusy(); }
  static FakeAiServer::Response propose(const QJsonArray &files) {
    return FakeAiServer::ollama(
        {}, {FakeAiServer::call("propose_edit",
                                {{"summary", "Fix"}, {"files", files}})});
  }
  static QJsonObject edit(const QString &path, const QString &from,
                          const QString &to) {
    return {{"path", path},
            {"edits",
             QJsonArray{QJsonObject{{"old_text", from}, {"new_text", to}}}}};
  }
  int chats() const { return m_server->requestsTo("/api/chat").size(); }

  const QString m_originalDir = QDir::currentPath();
  QScopedPointer<QTemporaryDir> m_dir;
  QString m_root;
  QScopedPointer<FakeAiServer> m_server;
  QScopedPointer<MainWindow> m_window;
  QList<FakeAiServer::Response> m_script;
};

void TestMainWindow::init() {
  m_dir.reset(new QTemporaryDir);
  m_root = QFileInfo(m_dir->path()).canonicalFilePath() + "/project";
  QDir().mkpath(m_root);
  m_script.clear();
  m_server.reset(new FakeAiServer);
  m_server->handler = [this](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (FakeAiServer::ollamaDiscovery(request, {"m", "other"},
                                      {"completion", "tools", "insert"},
                                      &response))
      return response;
    return m_script.isEmpty() ? FakeAiServer::ollama({"done"})
                              : m_script.takeFirst();
  };
  // Settings of an earlier test must not decide anything here.
  SettingsManager::instance().loadSettings();
  AiService::instance().setSettings({});
  SettingsManager::instance().setValue("openTabs", QJsonArray());
  SettingsManager::instance().setValue("lastProjectPath", QString());
  SettingsManager::instance().saveSettings();
  m_window.reset(new MainWindow);
  m_window->resize(1200, 800);
  m_window->show();
  QVERIFY(QTest::qWaitForWindowActive(m_window.data()));
  m_window->setProjectRootPath(m_root);
}

void TestMainWindow::cleanup() {
  for (LightpadTabWidget *tabs : m_window->allTabWidgets())
    for (TextArea *area : tabs->findChildren<TextArea *>())
      area->document()->setModified(false);
  m_window.reset();
  m_server.reset();
  QDir::setCurrent(m_originalDir);
}

void TestMainWindow::testNothingHappensUntilAsked() {
  QSignalSpy sent(AiService::instance().network(),
                  &AiNetworkTransport::requestSent);
  useServer();
  m_window->openFileAndAddToNewTab(write("a.cpp", "int a;\n"));
  editor()->setFocus();
  QTest::keyClicks(editor(), "int b = ");
  panel();
  m_window->showAiPanel();
  QTest::qWait(300);
  QCOMPARE(sent.size(), 0);
  QVERIFY(m_server->requests.isEmpty());
  QVERIFY(m_window->m_aiStatusButton->isVisible());
  QVERIFY(m_window->m_aiStatusButton->toolTip().contains("Offline only"));
}

// Open a project, choose a model, ask with a scoped context, let the agent
// change two files, approve, run the tests and revert.
void TestMainWindow::testWholeWorkflow() {
  const QString main = write("main.txt", "alpha\nbeta\ngamma\n");
  write("lib/util.txt", "one\n");
  write("unrelated.txt", "mine\n");
  m_window->openFileAndAddToNewTab(main);
  AiSetupDialog setup(AiService::instance());
  setup.setCandidates({{"Test", "ollama", m_server->url()}});
  setup.search();
  auto *models = setup.findChild<QComboBox *>("aiSetupModel");
  QTRY_COMPARE(models->count(), 2);
  setup.findChild<QPushButton *>("aiSetupSave")->click();
  QVERIFY(AiService::instance().isReady(AiTask::Agent));
  m_window->showAiPanel();
  panel()->setAutoApprove(AiToolHost::AutoApprove::Nothing);

  // A scoped question.
  QTextCursor cursor = editor()->textCursor();
  cursor.setPosition(6);
  cursor.setPosition(10, QTextCursor::KeepAnchor);
  editor()->setTextCursor(cursor);
  panel()->attachSelection();
  m_script = {FakeAiServer::ollama({"It ", "is **beta**."})};
  say("What is this? See @lib/util.txt");
  QTRY_VERIFY(idle() && chats() == 1);
  const QByteArray sent = m_server->requestsTo("/api/chat").last().body;
  QVERIFY(sent.contains("beta"));
  QVERIFY(sent.contains("lib/util.txt"));
  QVERIFY(!sent.contains("gamma")); // Not part of the selection.
  QTRY_VERIFY(part<QTextBrowser>("aiTranscript")
                  ->toPlainText()
                  .contains("It is beta."));

  // The agent.
  TestConfiguration tests;
  tests.id = "sh-ai";
  tests.name = "sh-ai";
  tests.command = "/bin/sh";
  tests.args = QStringList{
      "-c", "if grep -q BETA main.txt; then echo 'ok 1 - beta'; else echo "
            "'not ok 1 - beta'; fi; echo 1..1"};
  tests.workingDirectory = m_root;
  tests.outputFormat = "tap";
  TestConfigurationManager::instance().addConfiguration(tests);
  TestConfigurationManager::instance().setDefaultConfigurationId("sh-ai");
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  m_script = {propose({edit("main.txt", "beta", "BETA"),
                       edit("lib/util.txt", "one", "ONE")}),
              FakeAiServer::ollama({}, {FakeAiServer::call("run_tests", {})}),
              FakeAiServer::ollama({"All done."})};
  say("Make it upper case");
  auto *approval = part<QFrame>("aiApproval");
  QTRY_VERIFY(approval->isVisible());
  QCOMPARE(read("main.txt"), QByteArray("alpha\nbeta\ngamma\n"));
  QVERIFY(part<QLabel>("aiApprovalTitle")->text().contains("2 file"));
  part<QPushButton>("aiApprove")->click();
  QCOMPARE(read("main.txt"), QByteArray("alpha\nBETA\ngamma\n"));
  QCOMPARE(read("lib/util.txt"), QByteArray("ONE\n"));
  QCOMPARE(documentText(editor()->document()), QString("alpha\nBETA\ngamma\n"));
  QVERIFY(!editor()->changesUnsaved());
#ifndef Q_OS_WIN
  QTRY_VERIFY(approval->isVisible());
  QVERIFY(
      part<QPlainTextEdit>("aiApprovalDetail")->toPlainText().contains("grep"));
  part<QPushButton>("aiApprove")->click();
#endif
  QTRY_VERIFY(idle());
  QVERIFY(!approval->isVisible());
  bool passed = false;
  for (const AiEntry &entry : panel()->conversation().entries())
    passed = passed ||
             (entry.tool == "run_tests" && entry.status == AiEntry::Status::Ok);
  QVERIFY(passed);

  // The user goes on working; reverting keeps that.
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("delta\n");
  const QStringList checkpoints = panel()->conversation().checkpoints();
  QCOMPARE(checkpoints.size(), 1);
  const AiPathPolicy policy = m_window->aiPolicy();
  AiTransaction revert(*m_window->m_aiWorkspace, policy,
                       panel()->checkpoints());
  revert.revert(checkpoints.first());
  QCOMPARE(documentText(editor()->document()),
           QString("alpha\nbeta\ngamma\ndelta\n"));
  QVERIFY(editor()->changesUnsaved());
  QCOMPARE(read("lib/util.txt"), QByteArray("one\n"));
  QCOMPARE(read("unrelated.txt"), QByteArray("mine\n"));
}

void TestMainWindow::testSetupFindsServerAndSaves() {
  AiSetupDialog setup(AiService::instance());
  setup.setCandidates({{"Nothing", "ollama", QUrl("http://127.0.0.1:1")},
                       {"Test", "ollama", m_server->url()}});
  setup.search();
  QTRY_COMPARE(setup.findChild<QComboBox *>("aiSetupModel")->count(), 2);
  m_script = {FakeAiServer::ollama({"Hash maps ", "are fast."})};
  setup.findChild<QPushButton *>("aiSetupTry")->click();
  QTRY_COMPARE(
      setup.findChild<QPlainTextEdit *>("aiSetupOutput")->toPlainText(),
      QString("Hash maps are fast."));
  const AiSettings &settings = AiService::instance().settings();
  QCOMPARE(settings.connections.size(), 1);
  QVERIFY(settings.offlineOnly);
  QVERIFY(!settings.completionEnabled);
  setup.findChild<QPushButton *>("aiSetupSave")->click();
  QCOMPARE(AiService::instance().settings().connections.size(), 1);
}

void TestMainWindow::testSetupWithoutServer() {
  for (const auto &candidate : AiSetupDialog::defaultCandidates())
    QVERIFY(AiNetworkPolicy::isLoopback(candidate.url));
  AiSetupDialog setup(AiService::instance());
  setup.setCandidates({{"Nothing", "ollama", QUrl("http://127.0.0.1:1")}});
  setup.search();
  QTRY_VERIFY(setup.findChild<QLabel *>("aiSetupMessage")
                  ->text()
                  .contains("No model server"));
  QVERIFY(!setup.findChild<QPushButton *>("aiSetupSave")->isEnabled());
}

void TestMainWindow::testCancelAndSlowServer() {
  useServer();
  m_window->showAiPanel();
  auto slow = FakeAiServer::ollama({"one ", "two ", "three"});
  slow.delayMs = 150;
  slow.hang = true;
  m_script = {slow};
  say("Hello");
  QTRY_VERIFY(!panel()->conversation().entries().isEmpty() &&
              panel()->conversation().entries().last().text.contains("one"));
  QCOMPARE(part<QPushButton>("aiSend")->text(), QString("Stop"));
  part<QPushButton>("aiSend")->click();
  QVERIFY(idle());
  QTRY_COMPARE(m_server->aborted, 1);
  // The part that arrived stays, and the chat goes on.
  QVERIFY(panel()->conversation().entries()[1].text.contains("one"));
  m_script = {FakeAiServer::ollama({"fine"})};
  say("Again");
  QTRY_VERIFY(idle() &&
              panel()->conversation().entries().last().text == "fine");
}

void TestMainWindow::testBrokenTransportAndMissingModel() {
  useServer();
  m_window->showAiPanel();
  auto broken = FakeAiServer::ollama({"half"});
  broken.chunks = {broken.chunks.first(), "{\"mess"};
  broken.truncate = true;
  m_script = {broken};
  say("Hello");
  QTRY_VERIFY(idle());
  const AiEntry error = panel()->conversation().entries().last();
  QCOMPARE(error.status, AiEntry::Status::Failed);
  QVERIFY(!error.text.isEmpty());

  m_script = {FakeAiServer::json({{"error", "model \"m\" not found"}}, 404)};
  say("Hello");
  QTRY_VERIFY(idle());
  QVERIFY2(panel()->conversation().entries().last().text.contains("m"),
           qPrintable(panel()->conversation().entries().last().text));

  // A server that is gone.
  m_server.reset();
  say("Hello");
  QTRY_VERIFY(idle());
  QCOMPARE(panel()->conversation().entries().last().status,
           AiEntry::Status::Failed);
}

void TestMainWindow::testMessageStaysWithoutModel() {
  m_window->showAiPanel();
  QVERIFY(part<QFrame>("aiBanner")->isVisible());
  say("Precious text");
  QCOMPARE(part<QPlainTextEdit>("aiInput")->toPlainText(),
           QString("Precious text"));
  QVERIFY(panel()->conversation().entries().isEmpty());
}

void TestMainWindow::testStaleBufferIsNotOverwritten() {
  useServer();
  m_window->openFileAndAddToNewTab(write("a.txt", "one\ntwo\n"));
  m_window->showAiPanel();
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  m_script = {propose({edit("a.txt", "one", "ONE")}),
              FakeAiServer::ollama({"ok"})};
  say("Go");
  QTRY_VERIFY(part<QFrame>("aiApproval")->isVisible());
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("typed meanwhile\n");
  part<QPushButton>("aiApprove")->click();
  QTRY_VERIFY(idle());
  QCOMPARE(documentText(editor()->document()),
           QString("one\ntwo\ntyped meanwhile\n"));
  QCOMPARE(read("a.txt"), QByteArray("one\ntwo\n"));
}

void TestMainWindow::testUnsavedBufferStaysUnsaved() {
  useServer();
  m_window->openFileAndAddToNewTab(write("a.txt", "one\r\ntwo\r\n"));
  editor()->moveCursor(QTextCursor::End);
  editor()->insertPlainText("draft é\n");
  m_window->showAiPanel();
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  m_script = {propose({edit("a.txt", "draft é", "final é")}),
              FakeAiServer::ollama({"ok"})};
  say("Go");
  QTRY_VERIFY(part<QFrame>("aiApproval")->isVisible());
  part<QPushButton>("aiApprove")->click();
  QTRY_VERIFY(idle());
  // The model saw the unsaved line, and saving stays the user's decision.
  QCOMPARE(documentText(editor()->document()), QString("one\ntwo\nfinal é\n"));
  QVERIFY(editor()->changesUnsaved());
  QCOMPARE(read("a.txt"), QByteArray("one\r\ntwo\r\n"));
  editor()->undo();
  QCOMPARE(documentText(editor()->document()), QString("one\ntwo\ndraft é\n"));
  editor()->redo();
  QVERIFY(m_window->save(m_root + "/a.txt"));
  QCOMPARE(read("a.txt"), QByteArray("one\r\ntwo\r\nfinal é\r\n"));
}

void TestMainWindow::testRestrictedPathsAreRefused() {
  useServer();
  write(".env", "TOKEN=s3cr3t-value\n");
  QFile outside(m_dir->path() + "/outside.txt");
  QVERIFY(outside.open(QIODevice::WriteOnly));
  outside.write("outside-value\n");
  outside.close();
  m_window->showAiPanel();
  say("Read @.env and @../outside.txt");
  QTRY_VERIFY(idle() && chats() == 1);
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  m_script = {FakeAiServer::ollama(
                  {}, {FakeAiServer::call("read_file", {{"path", ".env"}})}),
              propose({edit("../outside.txt", "outside", "changed")}),
              propose({QJsonObject{{"path", ".git/hooks/pre-commit"},
                                   {"content", "x"}}}),
              FakeAiServer::ollama({"ok"})};
  say("Go");
  QTRY_VERIFY(idle() && m_script.isEmpty());
  QVERIFY(!part<QFrame>("aiApproval")->isVisible());
  for (const auto &request : m_server->requests) {
    QVERIFY(!request.body.contains("s3cr3t-value"));
    QVERIFY(!request.body.contains("outside-value"));
  }
  QVERIFY(!QFile::exists(m_root + "/.git/hooks/pre-commit"));
}

void TestMainWindow::testInlineEdit() {
  useServer();
  m_window->openFileAndAddToNewTab(
      write("a.py", "def f():\n    return 1\n\n\nprint(f())\n"));
  QTextCursor cursor = editor()->textCursor();
  cursor.setPosition(0);
  cursor.setPosition(22, QTextCursor::KeepAnchor);
  editor()->setTextCursor(cursor);
  m_window->editWithAi();
  auto *dialog = m_window->findChild<AiEditDialog *>();
  QVERIFY(dialog);
  m_script = {
      FakeAiServer::ollama({"```python\ndef f():\n    return 2\n", "```"})};
  dialog->setInstruction("Return 2");
  dialog->findChild<QPushButton *>("aiEditGenerate")->click();
  QTRY_VERIFY(dialog->hasProposal());
  QVERIFY(dialog->findChild<QPlainTextEdit *>("aiDiffView")
              ->toPlainText()
              .contains("+    return 2"));
  const QString before = "def f():\n    return 1\n\n\nprint(f())\n";
  QCOMPARE(documentText(editor()->document()), before);
  dialog->findChild<QPushButton *>("aiEditApply")->click();
  QCOMPARE(documentText(editor()->document()),
           QString("def f():\n    return 2\n\n\nprint(f())\n"));
  editor()->undo();
  QCOMPARE(documentText(editor()->document()), before);
  QCOMPARE(read("a.py"), before.toUtf8());
}

void TestMainWindow::testInlineEditOfSymbol() {
  useServer();
  m_window->openFileAndAddToNewTab(
      write("a.py", "def f():\n    return 1\n\n\ndef g():\n    return 3\n"));
  QTextCursor cursor = editor()->textCursor();
  cursor.setPosition(15);
  editor()->setTextCursor(cursor);
  m_window->editWithAi(QString(), true);
  auto *dialog = m_window->findChild<AiEditDialog *>();
  QVERIFY(dialog);
  dialog->setInstruction("Shorter");
  m_script = {FakeAiServer::ollama({"```\nf = lambda: 1\n```"})};
  dialog->generate();
  QTRY_VERIFY(dialog->hasProposal());
  dialog->findChild<QPushButton *>("aiEditApply")->click();
  QCOMPARE(documentText(editor()->document()),
           QString("f = lambda: 1\n\n\ndef g():\n    return 3\n"));
}

void TestMainWindow::testInlineEditRefusesStaleText() {
  useServer();
  m_window->openFileAndAddToNewTab(write("a.txt", "one\n"));
  m_window->editWithAi("two");
  auto *dialog = m_window->findChild<AiEditDialog *>();
  QVERIFY(dialog && dialog->hasProposal());
  editor()->insertPlainText("x");
  dialog->findChild<QPushButton *>("aiEditApply")->click();
  QVERIFY(dialog->isVisible());
  QVERIFY(
      dialog->findChild<QLabel *>("aiEditMessage")->text().contains("changed"));
  QCOMPARE(documentText(editor()->document()), QString("xone\n"));
}

void TestMainWindow::testInlineEditRefusesSecretFiles() {
  useServer();
  m_window->openFileAndAddToNewTab(write(".env", "A=1\n"));
  bool told = false;
  QTimer::singleShot(200, this, [&]() {
    if (auto *box = QApplication::activeModalWidget()) {
      told = true;
      box->close();
    }
  });
  m_window->editWithAi();
  QVERIFY(told);
  QVERIFY(!m_window->findChild<AiEditDialog *>());
}

void TestMainWindow::testChatNeverWrites() {
  useServer();
  m_window->openFileAndAddToNewTab(write("a.txt", "one\n"));
  m_window->showAiPanel();
  m_script = {FakeAiServer::ollama(
      {"--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-one\n+two\n",
       "```txt\ntwo\n```"})};
  say("Change it");
  QTRY_VERIFY(idle() && chats() == 1);
  // Nothing that could change something is offered.
  QStringList offered;
  for (const QJsonValue &tool :
       m_server->requestsTo("/api/chat").last().json()["tools"].toArray())
    offered << tool["function"]["name"].toString();
  offered.sort();
  QCOMPARE(offered, QStringList({"get_diagnostics", "get_symbols", "list_files",
                                 "read_file", "search_project"}));
  QCOMPARE(read("a.txt"), QByteArray("one\n"));
  QCOMPARE(documentText(editor()->document()), QString("one\n"));
  auto *transcript = part<QTextBrowser>("aiTranscript");
  emit transcript->anchorClicked(QUrl("lightpad:copy?entry=1&block=0"));
  QCOMPARE(QApplication::clipboard()->text().trimmed(), QString("two"));
  // Applying opens a review, it does not write.
  emit transcript->anchorClicked(QUrl("lightpad:apply?entry=1&block=0"));
  QVERIFY(m_window->findChild<AiEditDialog *>());
  QCOMPARE(documentText(editor()->document()), QString("one\n"));
}

// Without a file being added by hand.
void TestMainWindow::testChatFindsFilesItself() {
  useServer();
  write("src/deep/needle.txt", "the answer is 42\n");
  m_window->openFileAndAddToNewTab(write("a.txt", "one\ntwo\n"));
  editor()->moveCursor(QTextCursor::End);
  m_window->showAiPanel();
  m_script = {
      FakeAiServer::ollama(
          {}, {FakeAiServer::call("search_project", {{"query", "answer"}})}),
      propose({edit("a.txt", "one", "1")}), // Not possible here.
      FakeAiServer::ollama({"It is 42."})};
  say("What is the answer?");
  QTRY_VERIFY(idle() && chats() == 3);
  // It is told what is open, and gets what it looked for.
  const auto requests = m_server->requestsTo("/api/chat");
  QVERIFY(requests.first().body.contains("a.txt"));
  QVERIFY(!requests.first().body.contains("two"));
  QVERIFY(requests[1].body.contains("the answer is 42"));
  QVERIFY(!part<QFrame>("aiApproval")->isVisible());
  QCOMPARE(read("a.txt"), QByteArray("one\ntwo\n"));
  QVERIFY(
      part<QTextBrowser>("aiTranscript")->toPlainText().contains("It is 42."));

  // A server elsewhere only gets what the user adds.
  AiSettings settings = AiService::instance().settings();
  settings.connections[0].url = "http://192.0.2.1:9";
  AiService::instance().setSettings(settings);
  QTRY_COMPARE(part<QToolButton>("aiPreviewContext")->text(),
               QString("Nothing added"));
}

void TestMainWindow::testModeListShowsWholeNames() {
  m_window->showAiPanel();
  auto *mode = part<QComboBox>("aiMode");
  mode->showPopup();
  QTRY_VERIFY(mode->view()->isVisible());
  QVERIFY2(mode->view()->viewport()->width() >=
               mode->view()->sizeHintForColumn(0),
           qPrintable(QString("%1 of %2")
                          .arg(mode->view()->viewport()->width())
                          .arg(mode->view()->sizeHintForColumn(0))));
  mode->hidePopup();
}

// Nothing may go on by itself when nobody does anything: a layout that
// answers its own changes takes all memory in the end.
void TestMainWindow::testLeftAlone() {
  useServer();
  m_window->openFileAndAddToNewTab(write("a.cpp", "int a;\n"));
  m_window->showAiPanel();
  part<QPlainTextEdit>("aiInput")->setPlainText("One line\nand another");
  m_script = {FakeAiServer::ollama({"```cpp\nint b;\n```\n\n| a | b |\n"
                                    "|---|---|\n| 1 | 2 |\n"})};
  part<QPushButton>("aiSend")->click();
  QTRY_VERIFY(idle() && chats() == 1);
  class Counter : public QObject {
  public:
    int layouts = 0;
    bool eventFilter(QObject *, QEvent *event) override {
      layouts += event->type() == QEvent::LayoutRequest ||
                 event->type() == QEvent::Resize;
      return false;
    }
  } counter;
  for (const int width : {360, 700}) {
    m_window->resizeDocks({m_window->aiDock}, {width}, Qt::Horizontal);
    QTest::qWait(400);
    counter.layouts = 0;
    qApp->installEventFilter(&counter);
    QTest::qWait(400);
    qApp->removeEventFilter(&counter);
    QVERIFY2(counter.layouts < 20,
             qPrintable(QString::number(counter.layouts)));
  }
}

void TestMainWindow::testSqlDraftDoesNotRun() {
  useServer();
  m_window->showAiPanel();
  m_script = {FakeAiServer::ollama({"```sql\nDELETE FROM t\n```"})};
  say("Clean up");
  QTRY_VERIFY(idle() && chats() == 1);
  emit part<QTextBrowser>("aiTranscript")
      ->anchorClicked(QUrl("lightpad:sql?entry=1&block=0"));
  const QString draft = documentText(editor()->document());
  QVERIFY(AiDatabase::isDraft(draft));
  QVERIFY(draft.contains("DELETE FROM t"));
}

void TestMainWindow::testAutoApproveInPanel() {
  using Auto = AiToolHost::AutoApprove;
  useServer();
  m_window->openFileAndAddToNewTab(write("a.txt", "one\ntwo\n"));
  m_window->showAiPanel();
  auto *button = part<QToolButton>("aiAutoApprove");
  QVERIFY(!button->isVisible()); // Chat cannot change anything.
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  QVERIFY(button->isVisible());

  // Everything is applied unless the user wants to be asked.
  AiSettings settings = AiService::instance().settings();
  settings.autoApprove = AiSettings().autoApprove;
  AiService::instance().setSettings(settings);
  QCOMPARE(button->text(), QString("Auto: all"));
  m_script = {
      propose({edit("a.txt", "one", "ONE")}),
      FakeAiServer::ollama(
          {}, {FakeAiServer::call("run_command", {{"command", "echo ran"}})}),
      FakeAiServer::ollama({"ok"})};
  say("Go");
  QTRY_VERIFY(idle() && chats() == 3);
  QVERIFY(!part<QFrame>("aiApproval")->isVisible());
  QCOMPARE(documentText(editor()->document()), QString("ONE\ntwo\n"));
  // Shown afterwards instead, with a way back.
  const QString shown = part<QTextBrowser>("aiTranscript")->toPlainText();
  QVERIFY2(shown.contains("-one") && shown.contains("+ONE"), qPrintable(shown));
  QVERIFY(shown.contains("Revert this change"));

  // Another choice is kept, also for the next project and the next start.
  const auto actions = button->menu()->actions();
  QCOMPARE(actions.size(), 3);
  actions[1]->trigger();
  QCOMPARE(button->text(), QString("Auto: edits"));
  actions[2]->trigger();
  QCOMPARE(button->text(), QString("Asks first"));
  QCOMPARE(panel()->tools().autoApprove(), Auto::Nothing);
  QDir().mkpath(m_dir->path() + "/elsewhere");
  m_window->setProjectRootPath(m_dir->path() + "/elsewhere");
  QCOMPARE(panel()->tools().autoApprove(), Auto::Nothing);
  QCOMPARE(AiSettings::fromJson(AiService::instance().settings().toJson())
               .autoApprove,
           Auto::Nothing);
}

void TestMainWindow::testSwitchModel() {
  useServer();
  m_window->showAiPanel();
  auto *button = part<QToolButton>("aiModelButton");
  QMenu *menu = button->menu();
  const auto entry = [menu](const QString &name) -> QAction * {
    for (QAction *action : menu->actions()) {
      if (action->text() == name)
        return action;
    }
    return nullptr;
  };
  // Opening the list is enough to see what the server has.
  menu->popup(button->mapToGlobal(QPoint(0, 0)));
  QTRY_VERIFY(entry("other"));
  QVERIFY(entry("m")->isChecked());
  entry("other")->trigger();
  menu->close();
  const auto model = [](AiTask task) {
    return AiService::instance().taskModel(task).model;
  };
  QCOMPARE(model(AiTask::Chat), QString("other"));
  QCOMPARE(model(AiTask::Agent), QString("other"));
  QCOMPARE(model(AiTask::Edit), QString("m"));
  m_script = {FakeAiServer::ollama({"hello"})};
  say("Hi");
  QTRY_VERIFY(idle() && chats() == 1);
  QCOMPARE(m_server->requestsTo("/api/chat").last().json()["model"].toString(),
           QString("other"));

  // Different models for chat and agent were chosen on purpose.
  AiSettings settings = AiService::instance().settings();
  settings.tasks[AiTask::Agent].model = "m";
  AiService::instance().setSettings(settings);
  settings.tasks[AiTask::Chat].model = "third";
  AiService::instance().setSettings(settings);
  menu->popup(button->mapToGlobal(QPoint(0, 0)));
  QTRY_VERIFY(entry("other"));
  entry("other")->trigger();
  menu->close();
  QCOMPARE(model(AiTask::Chat), QString("other"));
  QCOMPARE(model(AiTask::Agent), QString("m"));
}

void TestMainWindow::testTokenTotals() {
  useServer();
  m_window->showAiPanel();
  auto *label = part<QLabel>("aiUsage");
  QVERIFY(!label->isVisible());
  // The scripted server reports 12 tokens in and 5 out for each answer.
  say("One");
  QTRY_VERIFY(idle() && chats() == 1);
  QTRY_COMPARE(label->text(), QString("12 in · 5 out"));
  QVERIFY(label->isVisible());
  QVERIFY(!label->toolTip().contains("m on Local"));

  AiSettings settings = AiService::instance().settings();
  settings.tasks[AiTask::Chat].model = "other";
  AiService::instance().setSettings(settings);
  say("Two");
  QTRY_VERIFY(idle() && chats() == 2);
  QTRY_COMPARE(label->text(), QString("24 in · 10 out"));
  // Each model by itself.
  QVERIFY2(label->toolTip().contains("other on Local: 12 in, 5 out"),
           qPrintable(label->toolTip()));

  // Kept with the chat, and gone with a new one.
  QList<AiEntry> saved;
  for (const AiEntry &entry : panel()->conversation().entries())
    saved << AiEntry::fromJson(entry.toJson());
  part<QToolButton>("aiNewChat")->click();
  QVERIFY(!label->isVisible());
  panel()->conversation().restore(saved);
  saved[1].usage.promptTokens = 123456;
  panel()->conversation().restore(saved);
  AiService::instance().setSettings(settings); // Refreshes the panel.
  QCOMPARE(label->text(), QString("123k in · 10 out"));
}

void TestMainWindow::testReviewCanLeaveFilesOut() {
  useServer();
  write("a.txt", "a\n");
  write("b.txt", "b\n");
  m_window->showAiPanel();
  part<QComboBox>("aiMode")->setCurrentIndex(1);
  m_script = {propose({edit("a.txt", "a", "A"), edit("b.txt", "b", "B")}),
              FakeAiServer::ollama({"ok"})};
  say("Go");
  QTRY_VERIFY(part<QFrame>("aiApproval")->isVisible());
  QTimer::singleShot(200, this, []() {
    auto *dialog =
        qobject_cast<AiReviewDialog *>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    dialog->findChild<QListWidget *>("aiReviewFiles")
        ->item(1)
        ->setCheckState(Qt::Unchecked);
    dialog->findChild<QPushButton *>("aiReviewApply")->click();
  });
  panel()->reviewPending();
  QTRY_VERIFY(idle());
  QCOMPARE(read("a.txt"), QByteArray("A\n"));
  QCOMPARE(read("b.txt"), QByteArray("b\n"));
  // The model is told what was left out.
  QVERIFY(m_server->requestsTo("/api/chat").last().body.contains("b.txt"));
}

void TestMainWindow::testProjectSwitchClosesChat() {
  useServer();
  m_window->showAiPanel();
  auto slow = FakeAiServer::ollama({"x"});
  slow.hang = true;
  m_script = {slow};
  say("Hello");
  QTRY_COMPARE(chats(), 1);
  QDir().mkpath(m_dir->path() + "/second");
  m_window->setProjectRootPath(m_dir->path() + "/second");
  QVERIFY(idle());
  QVERIFY(panel()->conversation().entries().isEmpty());
}

void TestMainWindow::testHistoryAndRetention() {
  useServer();
  AiChatHistory().clearAll();
  m_window->showAiPanel();
  say("Remember me");
  QTRY_VERIFY(idle() && chats() == 1);
  QCOMPARE(AiChatHistory().list(m_root).size(), 1);
  part<QToolButton>("aiNewChat")->click();
  QVERIFY(panel()->conversation().entries().isEmpty());

  AiSettings settings = AiService::instance().settings();
  settings.keepHistory = false;
  AiService::instance().setSettings(settings);
  say("Forget me");
  QTRY_VERIFY(idle() && chats() == 2);
  QCOMPARE(AiChatHistory().list(m_root).size(), 1);
  part<QToolButton>("aiNewChat")->click();
  QCOMPARE(AiChatHistory().list(m_root).size(), 1);
  AiChatHistory().clearAll();
}

void TestMainWindow::testSettingsPage() {
  useServer();
  QScopedPointer<QWidget> page(m_window->createAiSettingsPage(nullptr));
  page->resize(700, 900);
  page->show();
  auto *combo = page->findChild<QComboBox *>("aiModel_chat");
  QVERIFY(combo);
  QCOMPARE(combo->currentData().toStringList(), QStringList({"c", "m"}));
  page->findChild<QPushButton *>("aiServerConnect")->click();
  QTRY_COMPARE(combo->count(), 3);
  combo->setCurrentIndex(2);
  emit combo->activated(2);
  QCOMPARE(AiService::instance().taskModel(AiTask::Chat).model,
           QString("other"));
  QCOMPARE(AiService::instance().taskModel(AiTask::Agent).model, QString("m"));
  page->findChild<QCheckBox *>("aiKeepHistory")->click();
  QVERIFY(!AiService::instance().settings().keepHistory);
  // Tools that write cannot be set to run without asking.
  auto *permissions = page->findChild<QTableWidget *>("aiPermissions");
  bool found = false;
  for (int row = 0; row < permissions->rowCount(); ++row) {
    if (permissions->item(row, 0)->text() != "propose_edit")
      continue;
    found = true;
    auto *choice = qobject_cast<QComboBox *>(permissions->cellWidget(row, 2));
    QCOMPARE(choice->findText("Allow"), -1);
  }
  QVERIFY(found);
  // A new start reads the same settings back.
  AiService again;
  again.loadSettings();
  QCOMPARE(again.taskModel(AiTask::Chat).model, QString("other"));
}

void TestMainWindow::testSuggestionInEditor() {
  useServer();
  AiSettings settings = AiService::instance().settings();
  settings.completionEnabled = true;
  AiService::instance().setSettings(settings);
  FakeAiServer::Response answer;
  answer.chunks = {FakeAiServer::line({{"response", "42;"}, {"done", true}})};
  m_script = {answer};
  m_window->openFileAndAddToNewTab(write("a.cpp", ""));
  editor()->setFocus();
  QTRY_VERIFY(editor()->hasFocus());
  QTest::keyClicks(editor(), "int a = ");
  auto *ghost = editor()->findChild<AiGhostText *>();
  QVERIFY(ghost);
  QTRY_VERIFY(ghost->isShowing());
  QTest::keyClick(editor(), Qt::Key_Tab);
  QVERIFY(documentText(editor()->document()).contains("int a = 42;"));
}

void TestMainWindow::testDebugPreview() {
  useServer();
  write("main.py", "def f(x):\n    return 1 / x\n\nf(0)\n");
  AiDebugSnapshot snapshot;
  snapshot.session = "app";
  snapshot.reason = "exception";
  snapshot.exception = "ZeroDivisionError";
  DapStackFrame frame;
  frame.id = 1;
  frame.name = "f";
  frame.line = 2;
  frame.source.path = m_root + "/main.py";
  snapshot.frames = {frame};
  snapshot.variables = {{"Locals", "x", "int", "0", false},
                        {"Locals", "api_key", "str", "'zzz-key'", true}};
  // The program has moved on by the time the user says yes.
  QString preview;
  QTimer::singleShot(200, this, [&]() {
    auto *dialog =
        qobject_cast<AiContextDialog *>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    for (const AiContextItem &item : dialog->bundle().items)
      preview += item.text + '\n';
    dialog->findChild<QCheckBox *>("aiContextOption")->click();
    QVERIFY(dialog->bundle().render().contains("zzz-key"));
    dialog->findChild<QPushButton *>("aiContextSend")->click();
  });
  m_window->askAboutStop(snapshot);
  QVERIFY2(preview.contains("ZeroDivisionError"), qPrintable(preview));
  QVERIFY(preview.contains("return 1 / x"));
  QVERIFY(!preview.contains("zzz-key"));
  QTest::qWait(100);
  QCOMPARE(chats(), 0);
}

void TestMainWindow::testClosingWhileAnswering() {
  useServer();
  m_window->showAiPanel();
  auto slow = FakeAiServer::ollama({"x"});
  slow.hang = true;
  m_script = {slow, slow};
  say("Hello");
  m_window->openFileAndAddToNewTab(write("a.txt", "one\n"));
  m_window->editWithAi();
  auto *dialog = m_window->findChild<AiEditDialog *>();
  dialog->setInstruction("x");
  dialog->generate();
  QTRY_COMPARE(chats(), 2);
  m_window.reset();
  QTRY_COMPARE(AiService::instance().activeRequests(), 0);
  m_window.reset(new MainWindow);
}

void TestMainWindow::testUiStaysResponsive() {
  useServer();
  m_window->showAiPanel();
  // A long answer with code, as fast as the loopback delivers it.
  QStringList pieces;
  for (int i = 0; i < 1500; ++i)
    pieces << (i % 100 == 0 ? QString("\n```cpp\nint v%1;\n```\n").arg(i)
                            : QString("word%1 ").arg(i));
  m_script = {FakeAiServer::ollama(pieces)};
  qint64 longest = 0;
  QElapsedTimer clock;
  QTimer beat;
  connect(&beat, &QTimer::timeout, this,
          [&]() { longest = qMax(longest, clock.restart()); });
  say("Long please");
  clock.start();
  beat.start(5);
  QTRY_VERIFY_WITH_TIMEOUT(idle(), 60000);
  beat.stop();
  qInfo() << "longest pause of the event loop:" << longest << "ms";
  // Generous, because CI machines and instrumented builds are slow. The
  // baseline is in docs/AI_RELEASE_CHECKLIST.md.
  QVERIFY2(longest < 1500, qPrintable(QString::number(longest)));
  QVERIFY(
      part<QTextBrowser>("aiTranscript")->toPlainText().contains("word1499"));
}

QTEST_MAIN(TestMainWindow)
#include "test_aimainwindow.moc"
