#include "ai/aighosttext.h"
#include "core/textarea.h"
#include "editor/vimmode.h"
#include "fakeaiserver.h"
#include "settings/settingsmanager.h"

#include <QSignalSpy>
#include <QtTest>

class TestAiGhostText : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { SettingsManager::instance().loadSettings(); }
  void init();
  void cleanup();
  void testAcceptDismissAndUndo();
  void testAcceptWordByWord();
  void testTypingThroughKeepsTheRest();
  void testSlowAnswerIsNeverShownElsewhere();
  void testOnlyOneRequestWhileTyping();
  void testTypingIsNotDelayed();
  void testVimMode();
  void testOffByDefaultAndPerLanguage();
  void testFileFilter();
  void testFailuresPause();
  void testColdModelIsLoadedFirst();
  void testManualTriggerReportsFailure();
  void testReadOnlyAndSelection();

private:
  void type(const QString &text) { QTest::keyClicks(m_editor, text); }
  void suggest() {
    m_ghost->trigger();
    QTRY_VERIFY(m_ghost->isShowing());
  }
  static FakeAiServer::Response answer(const QString &text) {
    FakeAiServer::Response response;
    response.type = "application/x-ndjson";
    response.chunks = {
        FakeAiServer::line({{"response", text}, {"done", false}}),
        FakeAiServer::line(
            {{"response", ""}, {"done", true}, {"done_reason", "stop"}})};
    return response;
  }

  FakeAiServer *m_server = nullptr;
  AiService *m_service = nullptr;
  TextArea *m_editor = nullptr;
  AiGhostText *m_ghost = nullptr;
  FakeAiServer::Response m_answer;
  int m_loadMs = 0;
};

void TestAiGhostText::init() {
  m_answer = answer("return a + b;");
  m_server = new FakeAiServer;
  m_server->handler = [this](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (FakeAiServer::ollamaDiscovery(request, {"m"}, {"completion", "insert"},
                                      &response))
      return response;
    if (request.path == "/api/chat") {
      FakeAiServer::Response loaded = FakeAiServer::ollama({"x"});
      loaded.firstDelayMs = m_loadMs;
      return loaded;
    }
    return m_answer;
  };
  m_service = new AiService;
  AiSettings settings;
  AiConnection connection;
  connection.id = "c";
  connection.provider = "ollama";
  connection.url = m_server->url();
  settings.connections = {connection};
  settings.tasks[AiTask::Completion] = {"c", "m"};
  settings.completionEnabled = true;
  settings.completionDebounceMs = 100;
  m_service->setSettings(settings);
  m_editor = new TextArea;
  m_editor->resize(600, 300);
  m_editor->show();
  QVERIFY(QTest::qWaitForWindowActive(m_editor));
  m_editor->setFocus();
  m_ghost = new AiGhostText(m_editor, *m_service);
  // The other tests are about a model that is in memory already.
  m_loadMs = 0;
  if (qstrcmp(QTest::currentTestFunction(), "testColdModelIsLoadedFirst")) {
    m_service->warmUp(AiTask::Completion, this, [](const AiResult &) {});
    QTRY_VERIFY(m_service->isWarm(AiTask::Completion));
  }
}

void TestAiGhostText::testColdModelIsLoadedFirst() {
  // Loading takes longer than a suggestion may, and the user goes on typing.
  AiSettings settings = m_service->settings();
  settings.completionLatencyMs = 300;
  m_service->setSettings(settings);
  m_loadMs = 1200;
  type("secret ");
  QTRY_COMPARE(m_server->requestsTo("/api/chat").size(), 1);
  type("words ");
  QTest::qWait(300);
  type("more ");
  QTRY_VERIFY(m_ghost->isShowing());
  const auto loads = m_server->requestsTo("/api/chat");
  QCOMPARE(loads.size(), 1);
  QVERIFY(!loads.first().body.contains("secret"));
  const auto asked = m_server->requestsTo("/api/generate");
  QCOMPARE(asked.size(), 1);
  // The same context size, or Ollama would load the model once more.
  QCOMPARE(asked.first().json()["options"].toObject()["num_ctx"],
           loads.first().json()["options"].toObject()["num_ctx"]);
}

void TestAiGhostText::cleanup() {
  delete m_editor;
  delete m_service;
  delete m_server;
}

void TestAiGhostText::testAcceptDismissAndUndo() {
  type("x = ");
  QTRY_VERIFY(m_ghost->isShowing()); // By itself, after a pause.
  const QString before = m_editor->toPlainText();
  QVERIFY(!before.contains("return")); // Only drawn so far.
  QTest::keyClick(m_editor, Qt::Key_Escape);
  QVERIFY(!m_ghost->isShowing());
  QCOMPARE(m_editor->toPlainText(), before);

  suggest();
  const QString text = m_ghost->text();
  QTest::keyClick(m_editor, Qt::Key_Tab);
  QCOMPARE(m_editor->toPlainText(), before + text);
  QVERIFY(!m_ghost->isShowing());
  m_editor->undo();
  QCOMPARE(m_editor->toPlainText(), before);
}

void TestAiGhostText::testAcceptWordByWord() {
  m_editor->setPlainText("f ");
  m_editor->moveCursor(QTextCursor::End);
  suggest();
  QTest::keyClick(m_editor, Qt::Key_Right, Qt::ControlModifier);
  QCOMPARE(m_editor->toPlainText(), QString("f return"));
  QCOMPARE(m_ghost->text(), QString(" a + b;"));
  QTest::keyClick(m_editor, Qt::Key_Right, Qt::ControlModifier);
  QCOMPARE(m_editor->toPlainText(), QString("f return a"));
  QTest::keyClick(m_editor, Qt::Key_Tab);
  QCOMPARE(m_editor->toPlainText(), QString("f return a + b;"));
}

void TestAiGhostText::testTypingThroughKeepsTheRest() {
  m_editor->setPlainText("f ");
  m_editor->moveCursor(QTextCursor::End);
  suggest();
  const int requests = m_ghost->stats().requests;
  type("ret");
  QCoreApplication::processEvents();
  QCOMPARE(m_ghost->text(), QString("urn a + b;"));
  QTest::keyClick(m_editor, Qt::Key_Tab);
  QCOMPARE(m_editor->toPlainText(), QString("f return a + b;"));
  QCOMPARE(m_ghost->stats().requests, requests);
}

void TestAiGhostText::testSlowAnswerIsNeverShownElsewhere() {
  m_answer.firstDelayMs = 250;
  m_editor->setPlainText("one\ntwo");
  m_editor->moveCursor(QTextCursor::End);
  QSignalSpy shown(m_ghost, &AiGhostText::shown);
  m_ghost->trigger();
  QTRY_COMPARE(m_ghost->stats().requests, 1);
  m_editor->moveCursor(QTextCursor::Start); // The user is elsewhere now.
  QTest::qWait(400);
  QCOMPARE(shown.size(), 0);
  QVERIFY(!m_ghost->isShowing());
  QCOMPARE(m_ghost->stats().cancelled, 1);

  // The same for a change that leaves the cursor where it is.
  m_editor->moveCursor(QTextCursor::End);
  m_ghost->trigger();
  QTRY_COMPARE(m_ghost->stats().requests, 2);
  QTextCursor other(m_editor->document());
  other.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
  other.insertText("O");
  QTest::qWait(400);
  QCOMPARE(shown.size(), 0);
}

void TestAiGhostText::testOnlyOneRequestWhileTyping() {
  type("some words typed quickly");
  QTRY_VERIFY(m_ghost->stats().shown == 1);
  QCOMPARE(m_server->requestsTo("/api/generate").size(), 1);
}

void TestAiGhostText::testTypingIsNotDelayed() {
  // A model that takes seconds must not be felt in the editor.
  m_answer.firstDelayMs = 3000;
  m_ghost->trigger();
  QElapsedTimer clock;
  clock.start();
  const QString text(200, 'a');
  type(text);
  const qint64 withModel = clock.elapsed();
  QCOMPARE(m_editor->toPlainText(), text);
  QVERIFY2(withModel < 2000, qPrintable(QString::number(withModel)));
}

void TestAiGhostText::testVimMode() {
  m_editor->setVimModeEnabled(true);
  QTest::keyClick(m_editor, Qt::Key_I);
  type("x = ");
  QTRY_VERIFY(m_ghost->isShowing());
  QTest::keyClick(m_editor, Qt::Key_Escape);
  QVERIFY(!m_ghost->isShowing());
  // Escape keeps its Vim meaning, and Normal mode gets no suggestions.
  QCOMPARE(m_editor->vimMode()->mode(), VimEditMode::Normal);
  QCOMPARE(m_editor->toPlainText(), QString("x = "));
  m_ghost->trigger();
  QTest::qWait(100);
  QVERIFY(!m_ghost->isShowing());
}

void TestAiGhostText::testOffByDefaultAndPerLanguage() {
  QVERIFY(!AiSettings().completionEnabled);
  AiSettings settings = m_service->settings();
  settings.completionEnabled = false;
  m_service->setSettings(settings);
  type("a = ");
  QTest::qWait(250);
  QCOMPARE(m_ghost->stats().requests, 0);
  settings.completionEnabled = true;
  settings.completionDisabledLanguages = {m_editor->language()};
  m_service->setSettings(settings);
  if (!m_editor->language().isEmpty()) {
    type("b = ");
    QTest::qWait(250);
    QCOMPARE(m_ghost->stats().requests, 0);
  }
}

void TestAiGhostText::testFileFilter() {
  m_ghost->setFileFilter([](const QString &) { return false; });
  type("password = ");
  m_ghost->trigger();
  QTest::qWait(250);
  QCOMPARE(m_ghost->stats().requests, 0);
  QVERIFY(m_server->requestsTo("/api/generate").isEmpty());
}

void TestAiGhostText::testFailuresPause() {
  m_answer = FakeAiServer::json({{"error", "broken"}}, 500);
  QSignalSpy failed(m_ghost, &AiGhostText::failed);
  for (int i = 0; i < 3; ++i) {
    type("a ");
    QTRY_COMPARE(m_server->requestsTo("/api/generate").size(), i + 1);
    QTRY_COMPARE(m_service->activeRequests(), 0);
  }
  QTRY_COMPARE(failed.size(), 1);
  type("b ");
  QTest::qWait(250);
  QCOMPARE(m_server->requestsTo("/api/generate").size(), 3);
}

void TestAiGhostText::testManualTriggerReportsFailure() {
  m_answer = FakeAiServer::json({{"error", "broken"}}, 500);
  m_editor->setPlainText("a");
  QSignalSpy failed(m_ghost, &AiGhostText::failed);
  m_ghost->trigger();
  QTRY_COMPARE(failed.size(), 1);
}

void TestAiGhostText::testReadOnlyAndSelection() {
  m_editor->setPlainText("abc");
  m_editor->selectAll();
  m_ghost->trigger();
  m_editor->moveCursor(QTextCursor::End);
  m_editor->setReadOnly(true);
  m_ghost->trigger();
  QTest::qWait(100);
  QCOMPARE(m_ghost->stats().requests, 0);
}

QTEST_MAIN(TestAiGhostText)
#include "test_aighosttext.moc"
