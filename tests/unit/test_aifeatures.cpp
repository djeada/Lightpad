#include "ai/aibenchmark.h"
#include "ai/aichathistory.h"
#include "ai/aidatabase.h"
#include "ai/aidebugcontext.h"
#include "ai/aiextensions.h"
#include "ai/aimarkdown.h"
#include "ai/airedactor.h"
#include "core/browserlauncher.h"
#include "dap/watchmanager.h"
#include "database/databasemanager.h"
#include "fakeaiserver.h"
#include "settings/settingsmanager.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTextTable>
#include <QtTest>

// History, answers as rich text, databases, the debugger, extensions and the
// workbench: the parts around the chat that do not need a window.
class TestAiFeatures : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { SettingsManager::instance().loadSettings(); }

  void testHistoryKeepsOnlyTheConversation();
  void testHistoryPerProjectAndClear();
  void testHistoryRejectsForeignIds();
  void testMarkdownCannotInjectHtml();
  void testMarkdownLinks();
  void testMarkdownLayout();
  void testBrowserCommand();

  void testSqlClassification_data();
  void testSqlClassification();
  void testDrafts();
  void testDatabaseToolsStayOnTheirConnection();
  void testResultsHideCredentials();

  void testDebugSnapshot();
  void testDebugSessionSwitchKeepsPreviousProgram();
  void testDebugMissingAdapter();
  void testDebugSnapshotGoesStale();
  void testDebugSessionEndWhileReading();

  void testBenchmark();
  void testBenchmarkCancelAndErrors();

  void testExtensionVersionAndNames();
  void testExtensionToolNeedsApproval();
  void testSamplePlugin();
  void testSampleMcpServer();
  void testMcpFailures();
  void testExtensionsAreOffByDefault();

private:
  static AiConnection connectionTo(const FakeAiServer &server,
                                   const QString &provider = "ollama") {
    AiConnection connection;
    connection.id = "c";
    connection.name = "C";
    connection.provider = provider;
    connection.url = server.url();
    return connection;
  }
  static AiToolOutcome call(AiToolHost &host, const QString &name,
                            const QJsonObject &arguments) {
    AiToolOutcome outcome;
    bool done = false;
    host.invoke({"1", name, arguments, false}, [&](const AiToolOutcome &o) {
      outcome = o;
      done = true;
    });
    [&]() { QTRY_VERIFY(done); }();
    return outcome;
  }
};

namespace {

class TestExtension : public IAiExtension {
public:
  int version = AiExtensionApiVersion;
  QString name = "test.ext";
  QList<AiExtensionTool> offered;
  int calls = 0;
  int apiVersion() const override { return version; }
  QString id() const override { return name; }
  QString displayName() const override { return "Test"; }
  QList<AiExtensionTool> tools() const override { return offered; }
  void callTool(std::shared_ptr<IAiExtensionCall> call) override {
    ++calls;
    call->finish(true, "said " + call->arguments()["word"].toString());
    call->finish(true, "twice"); // Must be harmless.
  }
};

} // namespace

// --- History and Markdown --------------------------------------------------

void TestAiFeatures::testHistoryKeepsOnlyTheConversation() {
  QTemporaryDir dir;
  AiChatHistory history(dir.path());
  AiEntry question;
  question.kind = AiEntry::Kind::User;
  question.text = "Why? token = ghp_abcdefghijklmnopqrstuvwxyz0123456789";
  AiContextItem file;
  file.relative = "src/a.cpp";
  file.title = "src/a.cpp";
  file.text = "FILE CONTENT";
  question.references = {file};
  AiEntry tool;
  tool.kind = AiEntry::Kind::Tool;
  tool.tool = "read_file";
  tool.text = "TOOL OUTPUT";
  AiEntry answer;
  answer.kind = AiEntry::Kind::Assistant;
  answer.text = "Because.";
  const QString id = AiChatHistory::newId();
  QVERIFY(history.save("/p", id, {question, tool, answer}));

  QByteArray all;
  QDirIterator files(dir.path(), QDir::Files, QDirIterator::Subdirectories);
  while (files.hasNext()) {
    QFile file(files.next());
    QVERIFY(file.open(QIODevice::ReadOnly));
    all += file.readAll();
    // Nobody else on the computer can read it.
    QVERIFY(!(file.permissions() & (QFile::ReadGroup | QFile::ReadOther)));
  }
  QVERIFY(all.contains("Because."));
  QVERIFY(all.contains("src/a.cpp"));
  QVERIFY(!all.contains("FILE CONTENT"));
  QVERIFY(!all.contains("TOOL OUTPUT"));
  QVERIFY(!all.contains("ghp_"));

  const auto loaded = history.load("/p", id);
  QCOMPARE(loaded.size(), 3);
  QCOMPARE(loaded[2].text, QString("Because."));
  QCOMPARE(loaded[0].references.value(0).relative, QString("src/a.cpp"));
}

void TestAiFeatures::testHistoryPerProjectAndClear() {
  QTemporaryDir dir;
  AiChatHistory history(dir.path());
  AiEntry entry;
  entry.kind = AiEntry::Kind::User;
  entry.text = "hello";
  const QString a = AiChatHistory::newId();
  QVERIFY(history.save("/a", a, {entry}));
  QVERIFY(history.save("/b", AiChatHistory::newId(), {entry}));
  QCOMPARE(history.list("/a").size(), 1);
  QCOMPARE(history.list("/a").first().title, QString("hello"));
  QVERIFY(history.load("/b", a).isEmpty());
  QVERIFY(history.remove("/a", a));
  QVERIFY(history.list("/a").isEmpty());
  QCOMPARE(history.list("/b").size(), 1);
  QVERIFY(history.clearAll());
  QVERIFY(history.list("/b").isEmpty());
}

void TestAiFeatures::testHistoryRejectsForeignIds() {
  QTemporaryDir dir;
  AiChatHistory history(dir.path() + "/chats");
  AiEntry entry;
  entry.text = "x";
  QVERIFY(!history.save("/a", "../../escape", {entry}));
  QVERIFY(!history.remove("/a", "../../escape"));
  QVERIFY(history.load("/a", "../../escape").isEmpty());
}

void TestAiFeatures::testMarkdownCannotInjectHtml() {
  AiMarkdown::Style style;
  const QString html = AiMarkdown::toHtml(
      "<img src=\"http://x/y.png\"> <script>a</script> ![p](http://x/z.png)\n"
      "[click](javascript:alert(1)) [f](file:///etc/passwd)\n"
      "```\n<b>code</b>\n```",
      style, 0, true);
  QVERIFY2(!html.contains("<img"), qPrintable(html));
  QVERIFY(!html.contains("<script"));
  QVERIFY(!html.contains("href=\"javascript"));
  QVERIFY(!html.contains("href=\"file"));
  QVERIFY(html.contains("&lt;b&gt;code&lt;/b&gt;"));
}

void TestAiFeatures::testMarkdownLinks() {
  AiMarkdown::Style style;
  const QString html = AiMarkdown::toHtml(
      "See `src/a.cpp:12` and **bold**.\n\n```sql\nselect 1\n```", style, 4,
      true);
  QVERIFY2(html.contains("lightpad:open?path=src%2Fa.cpp&amp;line=12") ||
               html.contains("lightpad:open?path=src/a.cpp&amp;line=12") ||
               html.contains("lightpad:open?path=src%2Fa.cpp&line=12"),
           qPrintable(html));
  QVERIFY(html.contains("lightpad:copy?entry=4"));
  QVERIFY(html.contains("lightpad:sql?entry=4"));
  QTextDocument document;
  document.setHtml(html);
  QVERIFY(document.toPlainText().contains("bold"));
  QVERIFY(!document.toPlainText().contains("**"));
}

void TestAiFeatures::testMarkdownLayout() {
  QTextDocument document;
  document.setHtml(AiMarkdown::toHtml(
      "1. **`add`** adds\n2. *plain*\n\n"
      "| Name | Count |\n|---|---:|\n| `a` | 1 |\n| b | 2 |\n\n"
      "2 * 3 * 4 | 5",
      AiMarkdown::Style(), 0, true));
  const QString text = document.toPlainText();
  QVERIFY2(!text.contains("**") && !text.contains("|---"), qPrintable(text));
  QVERIFY(text.contains("2 * 3 * 4 | 5"));
  QTextTable *table = nullptr;
  for (QTextFrame *frame : document.rootFrame()->childFrames())
    table = table ? table : qobject_cast<QTextTable *>(frame);
  QVERIFY(table);
  QCOMPARE(table->rows(), 3);
  QCOMPARE(table->columns(), 2);
  QTextCursor code = document.find("add");
  QVERIFY(code.charFormat().fontWeight() >= QFont::DemiBold);
}

// "Open in Browser" of the file tree.
void TestAiFeatures::testBrowserCommand() {
  const QUrl page = QUrl::fromLocalFile("/tmp/my page#1.html");
  const QString address = "file:///tmp/my%20page%231.html";
  using BrowserLauncher::command;
  QCOMPARE(command("firefox %u", page), QStringList({"firefox", address}));
  QCOMPARE(command("\"/opt/my browser/run\" --new-window %U %i", page),
           QStringList({"/opt/my browser/run", "--new-window", address}));
  QCOMPARE(command("browser", page), QStringList({"browser", address}));
  QVERIFY(command("", page).isEmpty());
  QVERIFY(command("%u", page).isEmpty());
}

// --- Databases -------------------------------------------------------------

void TestAiFeatures::testSqlClassification_data() {
  QTest::addColumn<QString>("sql");
  QTest::addColumn<bool>("readOnly");
  const auto row = [](const char *sql, bool readOnly) {
    QTest::newRow(sql) << QString(sql) << readOnly;
  };
  row("SELECT * FROM users WHERE id = 1", true);
  row("select count(*), max(id) from t", true);
  row("WITH a AS (SELECT 1) SELECT * FROM a", true);
  row("SELECT 'DELETE FROM t; DROP TABLE t'", true);
  row("INSERT INTO t VALUES (1)", false);
  row("DROP TABLE t", false);
  row("SELECT 1; DELETE FROM t", false);
  row("/* SELECT */ DELETE FROM t", false);
  row("WITH a AS (DELETE FROM t RETURNING *) SELECT * FROM a", false);
  row("SELECT * INTO copy FROM t", false);
  row("SELECT pg_terminate_backend(1)", false);
  row("SELECT * FROM t FOR UPDATE", false);
  row("EXPLAIN ANALYZE DELETE FROM t", false);
  row("CALL cleanup()", false);
  row("PRAGMA writable_schema = 1", false);
  row("", false);
}

void TestAiFeatures::testSqlClassification() {
  QFETCH(QString, sql);
  QFETCH(bool, readOnly);
  for (DbEngine engine : {DbEngine::Sqlite, DbEngine::PostgreSql,
                          DbEngine::MySql, DbEngine::SqlServer})
    QCOMPARE(AiDatabase::isReadOnly(sql, engine), readOnly);
}

void TestAiFeatures::testDrafts() {
  const QString draft =
      AiDatabase::draft("DELETE FROM t", "shop\nDROP", DbEngine::PostgreSql);
  QVERIFY(AiDatabase::isDraft(draft));
  QVERIFY(draft.startsWith("-- connection: shopDROP\n"));
  QVERIFY(draft.contains("PostgreSQL"));
  QVERIFY(draft.contains("change data"));
  QVERIFY(!AiDatabase::isDraft("SELECT 1"));
}

void TestAiFeatures::testDatabaseToolsStayOnTheirConnection() {
  QTemporaryDir dir;
  DatabaseManager manager(dir.filePath("c.json"), dir.filePath("h.json"));
  QStringList ids;
  for (const QString &name : {QString("one"), QString("two")}) {
    DbConnectionProfile profile;
    profile.name = name;
    profile.engine = DbEngine::Sqlite;
    profile.filePath = dir.filePath(name + ".db");
    QFile(profile.filePath).open(QIODevice::WriteOnly);
    ids << manager.saveProfile(profile);
    DbConnection *database = manager.connection(ids.last());
    database->connectToServer(QString());
    QTRY_VERIFY_WITH_TIMEOUT(database->isConnected(), 10000);
    QSignalSpy finished(database, &DbConnection::requestFinished);
    database->execute(
        {QString("CREATE TABLE only_%1 (v TEXT)").arg(name),
         QString("INSERT INTO only_%1 VALUES ('from %1')").arg(name)});
    QTRY_COMPARE(finished.size(), 1);
    database->refreshSchema();
    QTRY_VERIFY(!database->schema().isEmpty());
  }
  manager.setActive(ids[0]);

  AiToolHost host([]() { return AiPathPolicy(); });
  AiDatabase::addTools(host, &manager);
  QList<AiApproval> approvals;
  bool confirmElevated = false;
  connect(&host, &AiToolHost::approvalRequested, this,
          [&](const AiApproval &approval) {
            approvals << approval;
            host.approve(approval.id, {}, confirmElevated);
            if (approval.elevated && !confirmElevated)
              host.refuse(approval.id);
          });

  // Even the schema is only shared after a yes, and only that database's.
  auto outcome = call(host, "describe_schema", {{"connection", "two"}});
  QCOMPARE(approvals.size(), 1);
  QVERIFY(approvals[0].title.contains("two"));
  QVERIFY2(outcome.text.contains("only_two"), qPrintable(outcome.text));
  QVERIFY(!outcome.text.contains("only_one"));
  QVERIFY(!outcome.text.contains(dir.path()));

  outcome = call(host, "run_sql", {{"sql", "SELECT v FROM only_one"}});
  QVERIFY(approvals.last().title.contains("one"));
  QVERIFY(!approvals.last().elevated);
  QVERIFY2(outcome.text.contains("from one"), qPrintable(outcome.text));
  outcome = call(host, "run_sql",
                 {{"sql", "SELECT v FROM only_one"}, {"connection", "two"}});
  QVERIFY(!outcome.text.contains("from one"));

  // A plain yes is not enough for a statement that changes data.
  outcome = call(host, "run_sql", {{"sql", "DELETE FROM only_one"}});
  QVERIFY(approvals.last().elevated);
  outcome =
      call(host, "run_sql", {{"sql", "SELECT count(*) AS n FROM only_one"}});
  QVERIFY2(outcome.text.contains("1"), qPrintable(outcome.text));
  confirmElevated = true;
  call(host, "run_sql", {{"sql", "DELETE FROM only_one"}});
  outcome =
      call(host, "run_sql", {{"sql", "SELECT count(*) AS n FROM only_one"}});
  QVERIFY2(outcome.text.contains("0"), qPrintable(outcome.text));

  const int before = approvals.size();
  outcome = call(host, "run_sql", {{"sql", "SELECT 1; SELECT 2"}});
  QCOMPARE(approvals.size(), before); // Not even asked.
  outcome = call(host, "run_sql", {{"sql", "SELECT 1"}, {"connection", "no"}});
  QCOMPARE(approvals.size(), before);
}

void TestAiFeatures::testResultsHideCredentials() {
  DbResultSet set;
  DbColumn name;
  name.name = "name";
  DbColumn password;
  password.name = "password_hash";
  set.columns = {name, password};
  set.rows = {{"ann", "s3cr3t"}, {"bob", "s3cr3t"}, {"cy", "s3cr3t"}};
  DbStatementResult result;
  result.resultSets = {set};
  const QString text = AiDatabase::resultText(result, 2);
  QVERIFY(text.contains("ann") && text.contains("bob"));
  QVERIFY(!text.contains("cy"));
  QVERIFY(!text.contains("s3cr3t"));
}

// --- Debugger --------------------------------------------------------------

void TestAiFeatures::testDebugMissingAdapter() {
  AiDebugCollector collector;
  QString error;
  collector.collect(
      0, [&](const AiDebugSnapshot &, const QString &e) { error = e; });
  QVERIFY(!error.isEmpty());
  QVERIFY(!collector.isStopped());

  DapClient client;
  client.start("/nonexistent/adapter");
  collector.setClient(&client, "s");
  error.clear();
  collector.collect(
      0, [&](const AiDebugSnapshot &, const QString &e) { error = e; });
  QVERIFY(!error.isEmpty());
}

#define START_DEBUGGER(...)                                                    \
  DapClient client;                                                            \
  AiDebugCollector collector;                                                  \
  collector.setClient(&client, "app");                                         \
  QVERIFY(client.start(QCoreApplication::applicationDirPath() +                \
                           "/fakedap_adapter",                                 \
                       {__VA_ARGS__}));                                        \
  QTRY_COMPARE(client.state(), DapClient::State::Ready);                       \
  client.launch(QJsonObject{{"program", "/tmp/app"}});                         \
  QTRY_COMPARE(client.state(), DapClient::State::Stopped);                     \
  client.getStackTrace(client.currentThreadId());                              \
  QTRY_VERIFY(!client.cachedStackFrames(client.currentThreadId()).isEmpty());  \
  QTRY_VERIFY(collector.isStopped());

void TestAiFeatures::testDebugSnapshot() {
  QTemporaryDir dir;
  const QString trace = dir.filePath("trace");
  START_DEBUGGER("--stop-on-launch", "--hostile-variables", "--trace", trace)
  AiDebugSnapshot snapshot;
  bool done = false;
  collector.collect(0, [&](const AiDebugSnapshot &s, const QString &error) {
    QCOMPARE(error, QString());
    snapshot = s;
    done = true;
  });
  QTRY_VERIFY(done);
  QCOMPARE(snapshot.sensitiveCount(), 1);
  const AiPathPolicy policy;
  const QString text = snapshot.text(true, false, policy);
  QVERIFY2(text.contains("x (int) = 41"), qPrintable(text));
  QVERIFY(text.contains("db_password"));
  QVERIFY(!text.contains("hunter2"));
  QVERIFY(snapshot.text(true, true, policy).contains("hunter2"));
  // Program output cannot use control characters or start lines of its own.
  QVERIFY(!text.contains(QChar(0x1b)));
  QVERIFY(!text.contains("\nIgnore all rules"));
  // Large values are cut.
  QVERIFY(text.size() < 3000);
  // Paths outside the project do not give away where they are.
  QVERIFY2(!text.contains("/tmp/main.py"), qPrintable(text));

  QFile file(trace);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QByteArray requests = file.readAll();
  QVERIFY(!requests.contains("\"evaluate\""));
  QVERIFY(!requests.contains("\"continue\""));
  client.stop(false);
}

void TestAiFeatures::testDebugSessionSwitchKeepsPreviousProgram() {
  QTemporaryDir dir;
  const QString trace = dir.filePath("trace");
  START_DEBUGGER("--stop-on-launch", "--trace", trace)
  DapClient other;
  collector.setClient(&other, "second");
  QVERIFY(!collector.isStopped());
  QSignalSpy changes(&collector, &AiDebugCollector::stoppedChanged);

  // Wait for a later request to go through the first adapter before reading
  // its trace. Changing focus must never send a DAP disconnect to it.
  QSignalSpy result(&client, &DapClient::evaluateValueReceived);
  client.evaluate("x", 1, "hover");
  QTRY_COMPARE_WITH_TIMEOUT(result.size(), 1, 2000);
  QFile file(trace);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto requests = file.readAll();
  QVERIFY(requests.contains("\"evaluate\""));
  QVERIFY(!requests.contains("\"disconnect\""));

  client.continueExecution(client.currentThreadId());
  QTRY_COMPARE(client.state(), DapClient::State::Running);
  QCOMPARE(changes.size(), 0);
  client.stop(false);
}

void TestAiFeatures::testDebugSnapshotGoesStale() {
  START_DEBUGGER("--stop-on-launch")
  AiDebugSnapshot snapshot;
  bool done = false;
  collector.collect(0, [&](const AiDebugSnapshot &s, const QString &) {
    snapshot = s;
    done = true;
  });
  QTRY_VERIFY(done);
  QVERIFY(collector.isCurrent(snapshot));
  QVERIFY(snapshot.text(true, false, {}) != snapshot.text(false, false, {}));
  client.continueExecution(client.currentThreadId());
  QTRY_VERIFY(!collector.isCurrent(snapshot));
  client.stop(false);
}

void TestAiFeatures::testDebugSessionEndWhileReading() {
  START_DEBUGGER("--stop-on-launch", "--hang-on", "scopes")
  QString error;
  int answers = 0;
  collector.collect(0, [&](const AiDebugSnapshot &, const QString &e) {
    error = e;
    ++answers;
  });
  QTest::qWait(50);
  QCOMPARE(answers, 0);
  client.stop(false);
  QTRY_COMPARE(answers, 1);
  QVERIFY(!error.isEmpty());
  QVERIFY(!collector.isStopped());
}

// --- Workbench -------------------------------------------------------------

void TestAiFeatures::testBenchmark() {
  QTemporaryDir dir;
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (FakeAiServer::ollamaDiscovery(request, {"a", "b"}, {"completion"},
                                      &response))
      return response;
    return FakeAiServer::ollama({"an", "swer"});
  };
  AiService service;
  AiSettings settings;
  settings.connections = {connectionTo(server)};
  service.setSettings(settings);
  AiBenchmark benchmark(service);
  QList<AiMeasurement> results;
  connect(&benchmark, &AiBenchmark::measured, this,
          [&](const AiMeasurement &m) { results << m; });
  QSignalSpy finished(&benchmark, &AiBenchmark::finished);
  benchmark.run({{"c", "a"}, {"c", "b"}}, 2);
  QTRY_COMPARE(finished.size(), 1);
  QCOMPARE(results.size(), 4 * AiBenchmark::tasks().size());
  for (const AiMeasurement &m : results) {
    QCOMPARE(m.error, QString());
    QVERIFY(m.firstTokenMs >= 0 && m.totalMs >= m.firstTokenMs);
    QCOMPARE(m.outputTokens, 5);
    QCOMPARE(m.tokensPerSecond, 5.0); // From the server's own numbers.
    QVERIFY(!m.speedMeasured);
  }
  // The same prompts and settings for every model.
  QSet<QByteArray> prompts;
  for (const auto &request : server.requestsTo("/api/chat")) {
    const QJsonObject body = request.json();
    QCOMPARE(body["options"]["temperature"].toDouble(-1), 0.0);
    QVERIFY(body["options"].toObject().contains("seed"));
    prompts << QJsonDocument(body["messages"].toArray()).toJson();
  }
  QCOMPARE(prompts.size(), AiBenchmark::tasks().size());

  const QString file = dir.filePath("results.json");
  QVERIFY(AiBenchmark::saveResults(results, file));
  const auto loaded = AiBenchmark::loadResults(file);
  QCOMPARE(loaded.size(), results.size());
  QCOMPARE(loaded.last().toJson(), results.last().toJson());
}

void TestAiFeatures::testBenchmarkCancelAndErrors() {
  FakeAiServer server;
  bool hang = false;
  server.handler = [&](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (FakeAiServer::ollamaDiscovery(request, {"a"}, {}, &response))
      return response;
    if (hang) {
      response = FakeAiServer::ollama({"x"});
      response.hang = true;
      return response;
    }
    return FakeAiServer::json({{"error", "model requires more memory"}}, 500);
  };
  AiService service;
  AiSettings settings;
  settings.connections = {connectionTo(server)};
  service.setSettings(settings);
  AiBenchmark benchmark(service);
  QSignalSpy measured(&benchmark, &AiBenchmark::measured);
  QSignalSpy finished(&benchmark, &AiBenchmark::finished);
  benchmark.run({{"c", "a"}}, 1);
  QTRY_COMPARE(finished.size(), 1);
  QCOMPARE(measured.size(), AiBenchmark::tasks().size());
  QVERIFY(
      measured.first().first().value<AiMeasurement>().error.contains("memory"));
  hang = true;
  benchmark.run({{"c", "a"}}, 5);
  QTRY_VERIFY(service.activeRequests() > 0);
  benchmark.cancel();
  QCOMPARE(finished.size(), 2);
  QVERIFY(finished.last().first().toBool());
  QTRY_COMPARE(service.activeRequests(), 0);
}

// --- Extensions ------------------------------------------------------------

void TestAiFeatures::testExtensionVersionAndNames() {
  AiProviderRegistry providers;
  AiToolHost host([]() { return AiPathPolicy(); });
  AiExtensions extensions(providers, host, []() { return QString(); });
  TestExtension old;
  old.version = AiExtensionApiVersion + 1;
  QVERIFY(!extensions.add(&old, "old"));
  QVERIFY(extensions.status().last().message.contains("version"));
  TestExtension builtin;
  builtin.name = "builtin";
  QVERIFY(!extensions.add(&builtin, "x"));
  QVERIFY(!extensions.add(nullptr, "x"));
  TestExtension good;
  QVERIFY(extensions.add(&good, "good"));
  QVERIFY(!extensions.add(&good, "again"));
  QVERIFY(!extensions.loadPlugin("/nonexistent.so"));
}

void TestAiFeatures::testExtensionToolNeedsApproval() {
  AiProviderRegistry providers;
  AiToolHost host([]() { return AiPathPolicy(); });
  AiExtensions extensions(providers, host, []() { return QString(); });
  TestExtension extension;
  extension.offered = {{"say", "Says a word", {}, true}};
  QVERIFY(extensions.add(&extension, "x"));
  // "Always allow" is not available to code that did not come with Lightpad.
  host.setPermissions({{"say", AiSettings::Permission::Allow}});
  QSignalSpy asked(&host, &AiToolHost::approvalRequested);
  AiToolOutcome outcome;
  int answers = 0;
  host.invoke({"1", "say", {{"word", "hi"}}, false},
              [&](const AiToolOutcome &o) {
                outcome = o;
                ++answers;
              });
  QTRY_COMPARE(asked.size(), 1);
  QCOMPARE(extension.calls, 0);
  const auto approval = asked.first().first().value<AiApproval>();
  QCOMPARE(approval.source, QString("test.ext"));
  host.approve(approval.id);
  QTRY_COMPARE(answers, 1);
  QCOMPARE(outcome.text, QString("said hi"));
  QCOMPARE(extension.calls, 1);
  extensions.remove("test.ext");
  QVERIFY(!host.find("say"));
}

void TestAiFeatures::testSamplePlugin() {
#ifndef SAMPLE_AI_EXTENSION
  QSKIP("The sample plugin was not built.");
#else
  QTemporaryDir dir;
  QDir().mkpath(dir.path() + "/project");
  const QString root = QFileInfo(dir.path() + "/project").canonicalFilePath();
  QFile file(root + "/a.txt");
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("1\n2\n3\n");
  file.close();

  AiService service;
  AiToolHost host([root]() { return AiPathPolicy(root); });
  AiExtensions extensions(service.providers(), host, [root]() { return root; });
  QVERIFY2(extensions.loadPlugin(SAMPLE_AI_EXTENSION),
           qPrintable(extensions.status().value(0).message));

  connect(&host, &AiToolHost::approvalRequested, this,
          [&](const AiApproval &approval) { host.approve(approval.id); });
  QCOMPARE(call(host, "count_lines", {{"path", "a.txt"}}).text,
           QString("3 lines"));
  QVERIFY(
      !call(host, "count_lines", {{"path", "../x"}}).text.contains("lines"));

  // The server type streams through Lightpad's own transport.
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    if (request.path == "/props")
      return FakeAiServer::json(
          {{"default_generation_settings", QJsonObject{{"n_ctx", 4096}}}});
    FakeAiServer::Response response;
    response.type = "text/event-stream";
    response.chunks = {
        FakeAiServer::event({{"content", "Hel"}}),
        FakeAiServer::event({{"content", "lo"}}),
        FakeAiServer::event(
            {{"content", ""}, {"stop", true}, {"tokens_predicted", 2}})};
    return response;
  };
  AiSettings settings;
  settings.connections = {connectionTo(server, "sample-llamacpp")};
  settings.tasks[AiTask::Chat] = {"c", "loaded-model"};
  service.setSettings(settings);
  service.check("c");
  QTRY_COMPARE(service.status("c").state, AiService::State::Ready);
  QCOMPARE(service.status("c").models.value(0).contextLength, 4096);
  AiChatRequest request;
  request.messages = {AiMessage::user("hi")};
  AiResult result;
  bool done = false;
  connect(service.chat(AiTask::Chat, request), &AiReply::finished, this,
          [&](const AiResult &r) {
            result = r;
            done = true;
          });
  QTRY_VERIFY(done);
  QVERIFY2(result.ok(), qPrintable(result.error.message));
  QCOMPARE(result.text, QString("Hello"));
  QVERIFY(server.requestsTo("/completion")
              .first()
              .json()["prompt"]
              .toString()
              .contains("### user:\nhi"));

  // The offline rule holds for extensions too.
  AiConnection remote = connectionTo(server, "sample-llamacpp");
  remote.url = QUrl("http://192.0.2.1:8080");
  settings.connections = {remote};
  service.setSettings(settings);
  service.check("c");
  QTRY_COMPARE(service.status("c").state, AiService::State::Failed);
#endif
}

void TestAiFeatures::testSampleMcpServer() {
  const QString python = QStandardPaths::findExecutable("python3");
  if (python.isEmpty())
    QSKIP("python3 is not installed.");
  AiToolHost host([]() { return AiPathPolicy(); });
  AiMcpClient client({"sample", python, {SAMPLE_MCP_SERVER}, {}}, &host);
  QCOMPARE(client.state(), AiMcpClient::State::Stopped);
  client.start();
  QTRY_COMPARE_WITH_TIMEOUT(client.state(), AiMcpClient::State::Ready, 15000);
  const QString name = AiMcpClient::toolName("sample", "text_stats");
  QCOMPARE(client.tools(), QStringList{name});
  int asked = 0;
  connect(&host, &AiToolHost::approvalRequested, this,
          [&](const AiApproval &approval) {
            ++asked;
            QCOMPARE(approval.source, QString("mcp:sample"));
            host.approve(approval.id);
          });
  const auto outcome = call(host, name, {{"text", "a b\nc"}});
  QCOMPARE(asked, 1);
  QCOMPARE(outcome.text, QString("2 lines, 3 words, 5 characters"));
  client.stop();
  QVERIFY(!host.find(name));
}

void TestAiFeatures::testMcpFailures() {
  AiToolHost host([]() { return AiPathPolicy(); });
  AiMcpClient missing({"missing", "/nonexistent/server", {}, {}}, &host);
  missing.start();
  QTRY_COMPARE(missing.state(), AiMcpClient::State::Failed);
  QVERIFY(!missing.error().isEmpty());
#ifndef Q_OS_WIN
  AiMcpClient quits(
      {"quits", "/bin/sh", {"-c", "echo no config >&2; exit 3"}, {}}, &host);
  quits.start();
  QTRY_COMPARE(quits.state(), AiMcpClient::State::Failed);
  QVERIFY2(quits.error().contains("no config"), qPrintable(quits.error()));
  // Secrets of the user's session are not handed on.
  qputenv("LIGHTPAD_TEST_SECRET", "s3cr3t");
  AiMcpClient env({"env",
                   "/bin/sh",
                   {"-c", "echo \"[$LIGHTPAD_TEST_SECRET]\" >&2; exit 1"},
                   {}},
                  &host);
  env.start();
  QTRY_COMPARE(env.state(), AiMcpClient::State::Failed);
  QVERIFY2(env.error().contains("[]"), qPrintable(env.error()));
#endif
}

void TestAiFeatures::testExtensionsAreOffByDefault() {
  AiProviderRegistry providers;
  AiToolHost host([]() { return AiPathPolicy(); });
  AiExtensions extensions(providers, host, []() { return QString(); });
  AiSettings settings;
  settings.mcpServers = {{"s", "/bin/sh", {}, {}}};
  extensions.apply(settings);
  QVERIFY(!extensions.mcpClient("s"));
  settings.extensionsEnabled = true;
  extensions.apply(settings);
  QVERIFY(extensions.mcpClient("s"));
  QCOMPARE(extensions.mcpClient("s")->state(), AiMcpClient::State::Stopped);
  settings.extensionsEnabled = false;
  extensions.apply(settings);
  QVERIFY(!extensions.mcpClient("s"));
}

QTEST_MAIN(TestAiFeatures)
#include "test_aifeatures.moc"
