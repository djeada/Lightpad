#include "ai/aifim.h"
#include "ai/aiservice.h"
#include "ai/ollamaprovider.h"
#include "ai/openaiprovider.h"
#include "fakeaiserver.h"
#include "settings/settingsmanager.h"

#include <QSignalSpy>
#include <QtTest>

class TestAiProvider : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { SettingsManager::instance().loadSettings(); }
  void testNetworkPolicy_data();
  void testNetworkPolicy();
  void testLoopbackAddresses();
  void testBlockedRequestReachesNobody();
  void testApiKeyIsNotSentUnencrypted();
  void testRedirectIsNotFollowed();
  void testOllamaChat();
  void testOllamaToolCallsAndErrors();
  void testIncompleteAndMalformedAnswers();
  void testCancelStopsTheRequest();
  void testTimeouts();
  void testOllamaModels();
  void testOllamaCompletionFormats();
  void testOpenAiChat();
  void testOpenAiToolCallPieces();
  void testOpenAiWithoutStreaming();
  void testOpenAiModelsAndKey();
  void testCleanCompletion_data();
  void testCleanCompletion();
  void testSettingsRoundTrip();
  void testSettingsNeverHoldTheSessionKey();
  void testServiceContactsNobodyByItself();
  void testServiceStates();
  void testSwitchingToOfflineStopsRemoteRequests();

private:
  AiResult wait(AiReply *reply, int timeout = 5000) {
    AiResult result;
    bool done = false;
    connect(reply, &AiReply::finished, this, [&](const AiResult &r) {
      result = r;
      done = true;
    });
    [&]() { QTRY_VERIFY_WITH_TIMEOUT(done, timeout); }();
    if (!done)
      result.error = {AiErrorKind::Http, "test timeout"};
    return result;
  }
  static AiConnection connectionTo(const FakeAiServer &server,
                                   const QString &provider = "ollama") {
    AiConnection connection;
    connection.id = "test";
    connection.name = "Test";
    connection.provider = provider;
    connection.url = server.url();
    return connection;
  }
  static AiChatRequest hello() {
    AiChatRequest request;
    request.model = "m";
    request.messages = {AiMessage::system("s"), AiMessage::user("hello")};
    return request;
  }
};

void TestAiProvider::testNetworkPolicy_data() {
  QTest::addColumn<QString>("url");
  QTest::addColumn<QString>("approved");
  QTest::addColumn<bool>("offline");
  QTest::addColumn<int>("verdict");
  using V = AiNetworkPolicy::Verdict;
  QTest::newRow("local") << "http://127.0.0.1:11434" << "" << true
                         << int(V::Allowed);
  QTest::newRow("remote-offline")
      << "https://ai.example.com" << "https://ai.example.com:443" << true
      << int(V::OfflineOnly);
  QTest::newRow("remote-unapproved")
      << "https://ai.example.com" << "" << false << int(V::NotApproved);
  QTest::newRow("remote-approved")
      << "https://ai.example.com/v1" << "https://ai.example.com:443" << false
      << int(V::Allowed);
  QTest::newRow("other-port")
      << "https://ai.example.com:444" << "https://ai.example.com:443" << false
      << int(V::NotApproved);
  QTest::newRow("downgraded")
      << "http://ai.example.com:443" << "https://ai.example.com:443" << false
      << int(V::NotApproved);
  QTest::newRow("lan") << "http://192.168.1.5:11434" << "" << true
                       << int(V::OfflineOnly);
  QTest::newRow("wildcard")
      << "http://0.0.0.0:11434" << "" << true << int(V::OfflineOnly);
  QTest::newRow("lookalike")
      << "http://127.0.0.1.example.com" << "" << true << int(V::OfflineOnly);
  QTest::newRow("userinfo")
      << "http://127.0.0.1@example.com" << "" << true << int(V::InvalidUrl);
  QTest::newRow("file") << "file:///etc/passwd" << "" << false
                        << int(V::InvalidUrl);
}

void TestAiProvider::testNetworkPolicy() {
  QFETCH(QString, url);
  QFETCH(QString, approved);
  QFETCH(bool, offline);
  QFETCH(int, verdict);
  QCOMPARE(int(AiNetworkPolicy{offline}.check(QUrl(url), approved)), verdict);
}

void TestAiProvider::testLoopbackAddresses() {
  for (const char *url : {"http://localhost:1", "http://127.8.9.1:1",
                          "http://[::1]:1", "http://LOCALHOST"})
    QVERIFY2(AiNetworkPolicy::isLoopback(QUrl(url)), url);
  for (const char *url : {"http://[::]:1", "http://10.0.0.1",
                          "http://localhost.example.com", "http://[fe80::1]"})
    QVERIFY2(!AiNetworkPolicy::isLoopback(QUrl(url)), url);
}

void TestAiProvider::testBlockedRequestReachesNobody() {
  AiNetworkTransport transport;
  QSignalSpy sent(&transport, &AiNetworkTransport::requestSent);
  QSignalSpy blocked(&transport, &AiNetworkTransport::requestBlocked);
  AiConnection connection;
  connection.url = QUrl("http://192.0.2.1:11434");
  const AiResult result =
      wait(OllamaProvider(connection, &transport).chat(hello()));
  QCOMPARE(result.error.kind, AiErrorKind::Blocked);
  QCOMPARE(sent.size(), 0);
  QCOMPARE(blocked.size(), 1);
}

void TestAiProvider::testApiKeyIsNotSentUnencrypted() {
  AiNetworkTransport transport;
  transport.setPolicy({false});
  QSignalSpy sent(&transport, &AiNetworkTransport::requestSent);
  AiConnection connection;
  connection.url = QUrl("http://192.0.2.1:80");
  connection.approvedOrigin = "http://192.0.2.1:80";
  connection.sessionKey = "k";
  const AiResult result =
      wait(OpenAiProvider(connection, &transport).listModels());
  QCOMPARE(result.error.kind, AiErrorKind::Blocked);
  QCOMPARE(sent.size(), 0);
}

void TestAiProvider::testRedirectIsNotFollowed() {
  FakeAiServer target;
  FakeAiServer server;
  server.handler = [&](const FakeAiServer::Request &) {
    FakeAiServer::Response response;
    response.status = 307;
    response.headers["Location"] = target.url().toEncoded() + "/api/chat";
    return response;
  };
  AiNetworkTransport transport;
  const AiResult result =
      wait(OllamaProvider(connectionTo(server), &transport).chat(hello()));
  QCOMPARE(result.error.kind, AiErrorKind::Blocked);
  QCOMPARE(target.requests.size(), 0);
}

void TestAiProvider::testOllamaChat() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &) {
    auto response = FakeAiServer::ollama({"Hel", "lo ", "wörld"});
    // Split in the middle of a line and of a UTF-8 sequence.
    const QByteArray all = response.chunks.join();
    const qsizetype cut = all.indexOf("w\xc3") + 2;
    response.chunks = {all.left(cut), all.mid(cut)};
    response.delayMs = 5;
    return response;
  };
  AiNetworkTransport transport;
  AiChatRequest request = hello();
  request.sampling.contextTokens = 4096;
  AiReply *reply =
      OllamaProvider(connectionTo(server), &transport).chat(request);
  QStringList pieces;
  connect(reply, &AiReply::textReceived, this,
          [&](const QString &text) { pieces << text; });
  const AiResult result = wait(reply);
  QVERIFY2(result.ok(), qPrintable(result.error.message));
  QCOMPARE(result.text, QString::fromUtf8("Hello wörld"));
  QCOMPARE(pieces.join(QString()), result.text);
  QCOMPARE(result.usage.promptTokens, 12);
  QCOMPARE(result.usage.generationMs, 1000.0);
  QCOMPARE(result.usage.loadMs, -1.0);
  const QJsonObject body = server.requests.first().json();
  QCOMPARE(body["options"]["num_ctx"].toInt(), 4096);
  QCOMPARE(body["messages"].toArray().size(), 2);
  QVERIFY(!server.requests.first().headers.contains("authorization"));
  QVERIFY(!server.requests.first().headers.contains("cookie"));
}

void TestAiProvider::testOllamaToolCallsAndErrors() {
  FakeAiServer server;
  FakeAiServer::Response response = FakeAiServer::ollama(
      {}, {FakeAiServer::call("read_file", {{"path", "a.txt"}})});
  server.handler = [&](const FakeAiServer::Request &) { return response; };
  AiNetworkTransport transport;
  OllamaProvider provider(connectionTo(server), &transport);
  AiChatRequest request = hello();
  request.tools = {{"read_file", "Reads", {{"type", "object"}}}};
  AiResult result = wait(provider.chat(request));
  QCOMPARE(result.toolCalls.size(), 1);
  QCOMPARE(result.toolCalls[0].name, QString("read_file"));
  QCOMPARE(result.toolCalls[0].arguments["path"].toString(), QString("a.txt"));
  QCOMPARE(server.requests.last().json()["tools"].toArray().size(), 1);

  response = FakeAiServer::json({{"error", "model 'm' not found"}}, 404);
  QCOMPARE(wait(provider.chat(hello())).error.kind, AiErrorKind::ModelNotFound);

  response = FakeAiServer::json({{"error", "out of memory"}}, 500);
  result = wait(provider.chat(hello()));
  QCOMPARE(result.error.kind, AiErrorKind::Http);
  QVERIFY(result.error.message.contains("out of memory"));

  response = FakeAiServer::ollama({"half"});
  response.chunks = {response.chunks[0],
                     FakeAiServer::line({{"error", "crashed"}})};
  result = wait(provider.chat(hello()));
  QCOMPARE(result.error.message, QString("crashed"));
  QCOMPARE(result.text, QString("half"));
}

void TestAiProvider::testIncompleteAndMalformedAnswers() {
  FakeAiServer server;
  FakeAiServer::Response response = FakeAiServer::ollama({"half", "x"});
  response.chunks.removeLast();
  server.handler = [&](const FakeAiServer::Request &) { return response; };
  AiNetworkTransport transport;
  OllamaProvider provider(connectionTo(server), &transport);
  AiResult result = wait(provider.chat(hello()));
  QCOMPARE(result.error.kind, AiErrorKind::IncompleteStream);
  QCOMPARE(result.text, QString("halfx"));

  response.truncate = true;
  QCOMPARE(wait(provider.chat(hello())).error.kind,
           AiErrorKind::IncompleteStream);

  response = {};
  response.chunks = {"<html>not a model</html>"};
  QCOMPARE(wait(provider.chat(hello())).error.kind,
           AiErrorKind::MalformedResponse);
  QCOMPARE(wait(provider.listModels()).error.kind,
           AiErrorKind::MalformedResponse);

  OpenAiProvider openai(connectionTo(server), &transport);
  QCOMPARE(wait(openai.chat(hello())).error.kind,
           AiErrorKind::MalformedResponse);
  response.chunks = {FakeAiServer::event(
      {{"choices",
        QJsonArray{QJsonObject{{"delta", QJsonObject{{"content", "a"}}}}}}})};
  result = wait(openai.chat(hello()));
  QCOMPARE(result.error.kind, AiErrorKind::IncompleteStream);
  QCOMPARE(result.text, QString("a"));
}

void TestAiProvider::testCancelStopsTheRequest() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &) {
    auto response = FakeAiServer::ollama({"first"});
    response.chunks.removeLast();
    response.hang = true;
    return response;
  };
  AiNetworkTransport transport;
  QPointer<AiReply> reply =
      OllamaProvider(connectionTo(server), &transport).chat(hello());
  QSignalSpy finished(reply, &AiReply::finished);
  QSignalSpy text(reply, &AiReply::textReceived);
  QTRY_COMPARE(text.size(), 1);
  reply->cancel();
  reply->cancel();
  QCOMPARE(finished.size(), 1);
  const auto result = finished[0][0].value<AiResult>();
  QCOMPARE(result.error.kind, AiErrorKind::Cancelled);
  QCOMPARE(result.text, QString("first"));
  QTRY_COMPARE(server.aborted, 1);
  QTRY_VERIFY(!reply);
}

void TestAiProvider::testTimeouts() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &) {
    auto response = FakeAiServer::ollama({"first"});
    response.chunks.removeLast();
    response.hang = true;
    return response;
  };
  AiNetworkTransport transport;
  OllamaProvider provider(connectionTo(server), &transport);
  AiChatRequest request = hello();
  request.timeouts = {3000, 100, 0};
  AiResult result = wait(provider.chat(request));
  QCOMPARE(result.error.kind, AiErrorKind::Timeout);
  QCOMPARE(result.text, QString("first"));
  request.timeouts = {3000, 3000, 100};
  QCOMPARE(wait(provider.chat(request)).error.kind, AiErrorKind::Timeout);
}

void TestAiProvider::testOllamaModels() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (FakeAiServer::ollamaDiscovery(request, {"a:1b", "b:7b"},
                                      {"completion", "insert"}, &response))
      return response;
    response.status = 404;
    return response;
  };
  AiNetworkTransport transport;
  OllamaProvider provider(connectionTo(server), &transport);
  AiResult result = wait(provider.listModels());
  QCOMPARE(result.models.size(), 2);
  // The list does not say what a model can do, and that is not "no".
  QCOMPARE(result.models[0].tools, AiSupport::Unknown);
  result = wait(provider.describeModel("a:1b"));
  QCOMPARE(result.models[0].contextLength, 32768);
  QCOMPARE(result.models[0].fillInMiddle, AiSupport::Yes);
  QCOMPARE(result.models[0].tools, AiSupport::No);
}

void TestAiProvider::testOllamaCompletionFormats() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    if (request.path == "/api/chat")
      return FakeAiServer::ollama({"x"});
    FakeAiServer::Response response;
    response.chunks = {
        FakeAiServer::line({{"response", "body"}, {"done", true}})};
    return response;
  };
  AiNetworkTransport transport;
  OllamaProvider provider(connectionTo(server), &transport);
  AiCompletionRequest request;
  request.prefix = "int a = ";
  request.suffix = ";\n";
  request.model = "anything";
  request.fillInMiddle = AiSupport::Yes;
  QCOMPARE(wait(provider.complete(request)).text, QString("body"));
  QCOMPARE(server.requests.last().json()["suffix"].toString(), QString(";\n"));

  request.fillInMiddle = AiSupport::Unknown;
  request.model = "qwen2.5-coder:1.5b";
  wait(provider.complete(request));
  QCOMPARE(server.requests.last().json()["prompt"].toString(),
           QString("<|fim_prefix|>int a = <|fim_suffix|>;\n<|fim_middle|>"));
  QVERIFY(server.requests.last().json()["raw"].toBool());

  request.model = "llama3.2";
  wait(provider.complete(request));
  QCOMPARE(server.requests.last().path, QByteArray("/api/chat"));
}

void TestAiProvider::testOpenAiChat() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &) {
    FakeAiServer::Response response;
    response.type = "text/event-stream";
    const auto delta = [](const QJsonObject &delta, QJsonValue reason) {
      return FakeAiServer::event(
          {{"choices", QJsonArray{QJsonObject{{"delta", delta},
                                              {"finish_reason", reason}}}}});
    };
    response.chunks = {
        ": keep-alive\n\n",
        delta({{"role", "assistant"}}, QJsonValue()),
        delta({{"content", "Hi"}}, QJsonValue()),
        delta({{"content", "!"}}, "length"),
        FakeAiServer::event({{"choices", QJsonArray()},
                             {"usage", QJsonObject{{"prompt_tokens", 7},
                                                   {"completion_tokens", 2}}}}),
        "data: [DONE]\n\n"};
    return response;
  };
  AiNetworkTransport transport;
  const AiResult result =
      wait(OpenAiProvider(connectionTo(server), &transport).chat(hello()));
  QVERIFY2(result.ok(), qPrintable(result.error.message));
  QCOMPARE(result.text, QString("Hi!"));
  QVERIFY(result.lengthLimited);
  QCOMPARE(result.usage.outputTokens, 2);
  QCOMPARE(server.requests.first().path, QByteArray("/v1/chat/completions"));
}

void TestAiProvider::testOpenAiToolCallPieces() {
  FakeAiServer server;
  const auto piece = [](int index, const QJsonObject &function,
                        const QString &id = QString()) {
    QJsonObject call{{"index", index}, {"function", function}};
    if (!id.isEmpty())
      call["id"] = id;
    return FakeAiServer::event(
        {{"choices",
          QJsonArray{QJsonObject{
              {"delta", QJsonObject{{"tool_calls", QJsonArray{call}}}}}}}});
  };
  server.handler = [&](const FakeAiServer::Request &) {
    FakeAiServer::Response response;
    response.chunks = {
        piece(0, {{"name", "read"}, {"arguments", "{\"pa"}}, "x1"),
        piece(1, {{"name", "bad"}, {"arguments", "{oops"}}, "x2"),
        piece(0, {{"arguments", "th\":\"f\"}"}}), "data: [DONE]\n\n"};
    return response;
  };
  AiNetworkTransport transport;
  const AiResult result =
      wait(OpenAiProvider(connectionTo(server), &transport).chat(hello()));
  QCOMPARE(result.toolCalls.size(), 2);
  QCOMPARE(result.toolCalls[0].id, QString("x1"));
  QCOMPARE(result.toolCalls[0].arguments["path"].toString(), QString("f"));
  QVERIFY(!result.toolCalls[0].malformed);
  QVERIFY(result.toolCalls[1].malformed);
}

void TestAiProvider::testOpenAiWithoutStreaming() {
  FakeAiServer server;
  const QJsonObject answer{
      {"choices",
       QJsonArray{QJsonObject{{"message", QJsonObject{{"content", "whole"}}},
                              {"finish_reason", "stop"}}}}};
  bool refuse = true;
  server.handler = [&](const FakeAiServer::Request &request) {
    if (refuse && request.json()["stream"].toBool())
      return FakeAiServer::json(
          {{"error", QJsonObject{{"message", "streaming not supported"}}}},
          400);
    return FakeAiServer::json(answer);
  };
  AiNetworkTransport transport;
  OpenAiProvider provider(connectionTo(server), &transport);
  QCOMPARE(wait(provider.chat(hello())).text, QString("whole"));
  QCOMPARE(server.requests.size(), 2);
  refuse = false; // Ignores "stream" instead of refusing it.
  QCOMPARE(wait(provider.chat(hello())).text, QString("whole"));
  QCOMPARE(server.requests.size(), 3);
}

void TestAiProvider::testOpenAiModelsAndKey() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    if (request.headers.value("authorization") != "Bearer secret")
      return FakeAiServer::json({{"error", "no"}}, 401);
    return FakeAiServer::json(
        {{"data",
          QJsonArray{QJsonObject{{"id", "x"}, {"max_model_len", 99}}}}});
  };
  AiNetworkTransport transport;
  AiConnection connection = connectionTo(server);
  connection.apiKeyEnv = "LIGHTPAD_TEST_AI_KEY";
  qunsetenv("LIGHTPAD_TEST_AI_KEY");
  QCOMPARE(wait(OpenAiProvider(connection, &transport).listModels()).error.kind,
           AiErrorKind::Authentication);
  qputenv("LIGHTPAD_TEST_AI_KEY", "secret");
  const AiResult result =
      wait(OpenAiProvider(connection, &transport).listModels());
  qunsetenv("LIGHTPAD_TEST_AI_KEY");
  QCOMPARE(result.models.size(), 1);
  QCOMPARE(result.models[0].contextLength, 99);
}

void TestAiProvider::testCleanCompletion_data() {
  QTest::addColumn<QString>("answer");
  QTest::addColumn<QString>("prefix");
  QTest::addColumn<QString>("suffix");
  QTest::addColumn<QString>("expected");
  QTest::newRow("plain") << "b + c" << "a = " << ";" << "b + c";
  QTest::newRow("marker") << "x<|endoftext|>junk" << "" << "" << "x";
  QTest::newRow("fence") << "```cpp\nfoo();\n```" << "" << "" << "foo();";
  QTest::newRow("repeats-line") << "return x" << "  return " << ";" << "x";
  QTest::newRow("suffix-overlap") << "b);" << "f(a, " << ");\n"
                                  << "b";
  QTest::newRow("blank") << " \n\t" << "" << "" << "";
}

void TestAiProvider::testCleanCompletion() {
  QFETCH(QString, answer);
  QFETCH(QString, prefix);
  QFETCH(QString, suffix);
  QFETCH(QString, expected);
  QCOMPARE(AiFim::clean(answer, prefix, suffix), expected);
}

void TestAiProvider::testSettingsRoundTrip() {
  AiSettings settings;
  QVERIFY(settings.offlineOnly);
  QVERIFY(!settings.completionEnabled);
  QVERIFY(settings.connections.isEmpty());
  AiConnection connection;
  connection.id = "c";
  connection.url = QUrl("http://localhost:1");
  settings.connections = {connection};
  settings.tasks[AiTask::Edit] = {"c", "m"};
  settings.toolPermissions["run"] = AiSettings::Permission::Deny;
  settings.mcpServers = {{"s", "cmd", {"a"}, {"HOME"}}};
  const AiSettings copy = AiSettings::fromJson(settings.toJson());
  QCOMPARE(copy.toJson(), settings.toJson());
  // Damaged settings fall back to the safe side.
  QVERIFY(AiSettings::fromJson({{"offlineOnly", "no"}}).offlineOnly);
  QCOMPARE(AiSettings::fromJson(
               {{"agent",
                 QJsonObject{{"permissions", QJsonObject{{"x", "always"}}}}}})
               .toolPermissions["x"],
           AiSettings::Permission::Ask);
}

void TestAiProvider::testSettingsNeverHoldTheSessionKey() {
  AiConnection connection;
  connection.id = "c";
  connection.sessionKey = "very-secret";
  AiSettings settings;
  settings.connections = {connection};
  QVERIFY(!QJsonDocument(settings.toJson()).toJson().contains("very-secret"));
}

void TestAiProvider::testServiceContactsNobodyByItself() {
  FakeAiServer server;
  AiSettings settings;
  settings.connections = {connectionTo(server)};
  settings.tasks[AiTask::Chat] = {"test", "m"};
  settings.completionEnabled = true;
  settings.save();
  AiService service;
  service.loadSettings();
  service.isReady(AiTask::Chat);
  service.setSettings(settings);
  QTest::qWait(150);
  QCOMPARE(server.requests.size(), 0);
}

void TestAiProvider::testServiceStates() {
  FakeAiServer server;
  server.handler = [](const FakeAiServer::Request &request) {
    FakeAiServer::Response response;
    if (!FakeAiServer::ollamaDiscovery(request, {"m"}, {"completion"},
                                       &response))
      response = FakeAiServer::ollama({"ok"});
    return response;
  };
  AiService service;
  AiSettings settings;
  service.setSettings(settings);
  QVERIFY(!service.isReady(AiTask::Chat));
  QCOMPARE(wait(service.chat(AiTask::Chat, hello())).error.kind,
           AiErrorKind::NotConfigured);
  settings.connections = {connectionTo(server)};
  settings.tasks[AiTask::Chat] = {"test", "m"};
  settings.tasks[AiTask::Edit] = {"test", "gone"};
  service.setSettings(settings);
  service.check("test");
  QCOMPARE(service.status("test").state, AiService::State::Checking);
  QTRY_COMPARE(service.status("test").state, AiService::State::Ready);
  QVERIFY(service.isReady(AiTask::Chat));
  QVERIFY(service.problem(AiTask::Edit).contains("gone"));
  QCOMPARE(wait(service.chat(AiTask::Chat, hello())).text, QString("ok"));

  AiReply *reply = service.chat(AiTask::Chat, hello());
  QSignalSpy finished(reply, &AiReply::finished);
  service.disconnectConnection("test");
  QCOMPARE(finished.size(), 1);
  QCOMPARE(service.activeRequests(), 0);
  QCOMPARE(service.status("test").state, AiService::State::Disconnected);
  QVERIFY(!service.isReady(AiTask::Chat));

  int described = 0;
  service.check("test");
  QTRY_COMPARE(service.status("test").state, AiService::State::Ready);
  service.ensureModelInfo(AiTask::Chat, this, [&](const AiModelInfo &info) {
    described = info.contextLength;
  });
  QTRY_COMPARE(described, 32768);
  settings.contextTokens = 4096;
  settings.maxOutputTokens = 1000;
  service.setSettings(settings);
  QCOMPARE(service.promptBudget(AiTask::Chat), 3096);
}

void TestAiProvider::testSwitchingToOfflineStopsRemoteRequests() {
  // A transport that never answers, so nothing leaves this computer.
  class SilentReply : public AiHttpReply {
  public:
    void abort() override {
      aborted = true;
      emit finished();
      deleteLater();
    }
    bool aborted = false;
  };
  class SilentTransport : public IAiTransport {
  public:
    AiHttpReply *send(const AiHttpRequest &) override {
      return new SilentReply;
    }
  } transport;
  AiService service(&transport);
  AiSettings settings;
  settings.offlineOnly = false;
  AiConnection connection;
  connection.id = "r";
  connection.provider = "ollama";
  connection.url = QUrl("https://ai.example.com");
  connection.approvedOrigin = "https://ai.example.com:443";
  settings.connections = {connection};
  settings.tasks[AiTask::Chat] = {"r", "m"};
  service.setSettings(settings);
  AiReply *reply = service.chat(AiTask::Chat, hello());
  QSignalSpy finished(reply, &AiReply::finished);
  settings.offlineOnly = true;
  service.setSettings(settings);
  QCOMPARE(finished.size(), 1);
  QVERIFY(!service.isReady(AiTask::Chat));
}

QTEST_MAIN(TestAiProvider)
#include "test_aiprovider.moc"
