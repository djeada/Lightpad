#include "ai/aichanges.h"
#include "ai/airedactor.h"

#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>

class TestAiEdit : public QObject {
  Q_OBJECT
private slots:
  void init();
  void cleanup();
  void testPathsStayInTheProject();
  void testSensitiveAndProtectedPaths();
  void testIgnoreFiles();
  void testRedaction();
  void testReplacements();
  void testRandomDiffsApplyBack();
  void testUnifiedPatches();
  void testDiffAgreesWithPatchTool();
  void testAnswerToReplacement();
  void testApplyAndRevert();
  void testRefusesStaleAndHostileChanges();
  void testFailedWriteRollsBack();
  void testRevertKeepsLaterEdits();
  void testLineEndingsAndBomSurvive();
  void testCheckpointPruning();

private:
  void write(const QString &name, const QByteArray &bytes) {
    const QString path = m_root + '/' + name;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
  }
  QByteArray read(const QString &name) {
    QFile file(m_root + '/' + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : "<missing>";
  }
  static QJsonObject edit(const QString &path, const QString &from,
                          const QString &to) {
    return {{"path", path},
            {"edits",
             QJsonArray{QJsonObject{{"old_text", from}, {"new_text", to}}}}};
  }
  QTemporaryDir *m_dir = nullptr;
  QString m_root;
};

void TestAiEdit::init() {
  m_dir = new QTemporaryDir;
  m_root = QFileInfo(m_dir->path()).canonicalFilePath() + "/project";
  QDir().mkpath(m_root);
}

void TestAiEdit::cleanup() { delete m_dir; }

void TestAiEdit::testPathsStayInTheProject() {
  using P = AiPathPolicy;
  write("src/a.cpp", "x");
  write("../outside.txt", "x");
  write("../project-two/b.txt", "x");
  QFile::link(m_root + "/../outside.txt", m_root + "/link.txt");
  QFile::link(m_root + "/..", m_root + "/up");
  QFile::link(m_root + "/../not-there", m_root + "/dangling");
  const P policy(m_root);
  QVERIFY(policy.resolve("src/a.cpp", P::Access::Read).ok());
  QVERIFY(policy.resolve(m_root + "/src/a.cpp", P::Access::Read).ok());
  QVERIFY(policy.resolve("src/../src/a.cpp", P::Access::Read).ok());
  QVERIFY(policy.resolve("new/dir/c.cpp", P::Access::Write).ok());
  for (const QString &path :
       {QString("../outside.txt"), QString("link.txt"),
        QString("up/outside.txt"), QString("up/new.txt"), QString("dangling"),
        QString("/etc/passwd"), m_root + "/../project-two/b.txt",
        QString("src/../../outside.txt")}) {
    QCOMPARE(policy.resolve(path, P::Access::Read).reason,
             P::Reason::OutsideProject);
    QCOMPARE(policy.resolve(path, P::Access::Write).reason,
             P::Reason::OutsideProject);
  }
  QCOMPARE(policy.resolve(QString("a") + QChar(0), P::Access::Write).reason,
           P::Reason::Invalid);
  QCOMPARE(policy.resolve("", P::Access::Write).reason, P::Reason::Invalid);
  QCOMPARE(policy.resolve("src", P::Access::Read).reason, P::Reason::NotAFile);
  QCOMPARE(policy.resolve(".", P::Access::Read).reason, P::Reason::NotAFile);
  QCOMPARE(policy.resolve("nope", P::Access::Read).reason, P::Reason::Missing);
  QCOMPARE(P().resolve("a", P::Access::Read).reason, P::Reason::NoProject);
  QVERIFY(policy.resolveFolder("src").ok());
  QVERIFY(!policy.resolveFolder("up").ok());
}

void TestAiEdit::testSensitiveAndProtectedPaths() {
  using P = AiPathPolicy;
  const P policy(m_root);
  for (const char *path :
       {".env", ".env.local", "conf/prod.env", "id_rsa", "certs/server.PEM",
        ".ssh/config", "secrets.yaml", ".npmrc", "infra/terraform.tfstate"})
    QCOMPARE(policy.resolve(path, P::Access::Write).reason,
             P::Reason::Sensitive);
  for (const char *path : {".env.example", "environment.cpp", "tokens.cpp",
                           "src/secretary.cpp", "keyboard.h"})
    QVERIFY2(policy.resolve(path, P::Access::Write).ok(), path);
  for (const char *path :
       {".git/hooks/pre-commit", ".GIT/config", "sub/.git/config",
        ".lightpad/launch.json", ".vscode/tasks.json"})
    QCOMPARE(policy.resolve(path, P::Access::Write).reason,
             P::Reason::Protected);
  write(".env", "A=1");
  QFile::link(m_root + "/.env", m_root + "/harmless.txt");
  QCOMPARE(policy.resolve("harmless.txt", P::Access::Read).reason,
           P::Reason::Sensitive);
  P::Options options;
  options.allowSensitive = ".env";
  QVERIFY(P(m_root, options).resolve(".env", P::Access::Read).ok());
}

void TestAiEdit::testIgnoreFiles() {
  using P = AiPathPolicy;
  write(".gitignore", "*.log\n!keep.log\n/out/\ntmp\n# c\ndocs/**/x.txt\n");
  write("sub/.gitignore", "local.txt\n");
  write(".aiignore", "private/\n");
  P policy(m_root);
  for (const char *path :
       {"a.log", "sub/b.log", "out/a.cpp", "sub/tmp/a.cpp", "docs/a/b/x.txt",
        "sub/local.txt", "private/a.cpp", "node_modules/m/i.js", "build/a.o"})
    QVERIFY2(policy.isExcluded(path, false), path);
  for (const char *path :
       {"keep.log", "sub/out/a.cpp", "local.txt", "a.cpp", "builder/a.cpp"})
    QVERIFY2(!policy.isExcluded(path, false), path);
  P::Options options;
  options.include = "build, a.log";
  options.exclude = "*.md";
  P custom(m_root, options);
  QVERIFY(!custom.isExcluded("build/a.o", false));
  QVERIFY(!custom.isExcluded("a.log", false));
  QVERIFY(custom.isExcluded("docs/readme.md", false));
}

void TestAiEdit::testRedaction() {
  int count = 0;
  const QString text = AiRedactor::redact(
      "password = \"hunter2222\"\nkey: AKIAABCDEFGHIJKLMNOP\n"
      "url=postgres://bob:s3cr3t@db/x\nGITHUB_TOKEN=abcdef123456\n"
      "password = readPassword()\nint tokens = 5;\n",
      &count);
  QCOMPARE(count, 4);
  for (const char *secret : {"hunter2222", "AKIA", "s3cr3t", "abcdef123456"})
    QVERIFY2(!text.contains(secret), secret);
  QVERIFY(text.contains("password = readPassword()"));
  QVERIFY(text.contains("int tokens = 5;"));
  QVERIFY(text.contains("postgres://bob:"));
  int again = 0;
  QCOMPARE(AiRedactor::redact(text, &again), text);
  QCOMPARE(again, 0);
  QVERIFY(AiRedactor::isSensitiveName("userPassword"));
  QVERIFY(AiRedactor::isSensitiveName("API_KEY"));
  QVERIFY(!AiRedactor::isSensitiveName("passenger"));
  QCOMPARE(AiRedactor::stripControls("\x1b[31mred\x1b[0m\a\r\nx"),
           QString("red\nx"));
}

void TestAiEdit::testReplacements() {
  QString error;
  const QString text = "one\ntwo\none\nthree\n";
  QCOMPARE(AiPatch::applyReplacements(text, {{"two", "2"}, {"three", "3"}}),
           std::optional<QString>("one\n2\none\n3\n"));
  QVERIFY(!AiPatch::applyReplacements(text, {{"one", "1"}}, &error));
  QVERIFY(error.contains("more than once"));
  QVERIFY(!AiPatch::applyReplacements(text, {{"four", "4"}}, &error));
  QVERIFY(!AiPatch::applyReplacements(text, {{"", "4"}}, &error));
  QVERIFY(!AiPatch::applyReplacements(
      text, {{"two\none", "a"}, {"one\nthree", "b"}}, &error));
  QVERIFY(!AiPatch::applyReplacements("aaa", {{"aa", "b"}}, &error));
  QVERIFY(!AiPatch::applyEdits("abc", {{2, 5, "x"}}));
}

void TestAiEdit::testRandomDiffsApplyBack() {
  QRandomGenerator random(7);
  const auto make = [&](int lines) {
    QString text;
    for (int i = 0; i < lines; ++i)
      text += QString::number(random.bounded(6)) + '\n';
    if (random.bounded(3) == 0 && !text.isEmpty())
      text.chop(1);
    return text;
  };
  for (int i = 0; i < 3000; ++i) {
    const QString a = make(random.bounded(14));
    const QString b = make(random.bounded(14));
    for (int context : {0, 1, 3}) {
      QString error;
      const auto direct =
          AiPatch::applyHunks(a, AiPatch::diffHunks(a, b, context), &error);
      QVERIFY2(direct && *direct == b,
               qPrintable(QString("[%1] [%2] %3: %4 -> %5")
                              .arg(a, b)
                              .arg(context)
                              .arg(error, direct.value_or("none"))));
      if (a == b) {
        QVERIFY(AiPatch::unifiedDiff(a, b, "f").isEmpty());
        continue;
      }
      const auto files =
          AiPatch::parseUnified(AiPatch::unifiedDiff(a, b, "f", context));
      QCOMPARE(files.size(), 1);
      const auto parsed = AiPatch::applyHunks(a, files[0].hunks, &error);
      QVERIFY2(parsed && *parsed == b, qPrintable(a + "|" + b + "|" + error));
    }
  }
}

void TestAiEdit::testUnifiedPatches() {
  QString error;
  const QString text = "a\nb\nc\nd\ne\n";
  // Wrong line numbers are fine as long as the text is unambiguous.
  auto files = AiPatch::parseUnified(
      "Sure:\n--- a/x\n+++ b/x\n@@ -40,3 +40,3 @@\n b\n-c\n+C\n d\n", &error);
  QCOMPARE(files.size(), 1);
  QCOMPARE(files[0].path, QString("x"));
  QCOMPARE(AiPatch::applyHunks(text, files[0].hunks),
           std::optional<QString>("a\nb\nC\nd\ne\n"));
  files = AiPatch::parseUnified("--- a/x\n+++ b/x\n@@ -9 +9 @@\n-z\n+C\n");
  QVERIFY(!AiPatch::applyHunks(text, files[0].hunks, &error));
  files = AiPatch::parseUnified("--- a/x\n+++ b/x\n@@ -9 +9 @@\n-b\n+C\n");
  QVERIFY(!AiPatch::applyHunks("b\nb\n", files[0].hunks, &error));
  QVERIFY(AiPatch::parseUnified("no patch", &error).isEmpty());
  QVERIFY(
      AiPatch::parseUnified("--- a/x\n+++ b/y\n@@ -1 +1 @@\n-a\n+b\n", &error)
          .isEmpty());
  QVERIFY(
      AiPatch::parseUnified("--- a/x\n+++ b/x\n@@ -1 +1 @@\n-a\noops\n", &error)
          .isEmpty());
}

void TestAiEdit::testDiffAgreesWithPatchTool() {
  const QString git = QStandardPaths::findExecutable("git");
  if (git.isEmpty())
    QSKIP("git is not installed");
  QRandomGenerator random(3);
  for (int i = 0; i < 25; ++i) {
    QStringList a, b;
    for (int line = 0; line < 40; ++line) {
      const QString text = QString::number(random.bounded(10));
      if (random.bounded(8))
        a << text;
      if (random.bounded(8))
        b << text;
    }
    const QString before = a.join('\n') + (i % 2 ? "\n" : "");
    const QString after = b.join('\n') + (i % 3 ? "\n" : "");
    write("f", before.toUtf8());
    write("p", AiPatch::unifiedDiff(before, after, "f").toUtf8());
    QProcess process;
    process.setWorkingDirectory(m_root);
    process.start(git, {"apply", "p"});
    QVERIFY(process.waitForFinished());
    QVERIFY2(process.exitCode() == 0, process.readAllStandardError());
    QCOMPARE(read("f"), after.toUtf8());
  }
}

void TestAiEdit::testAnswerToReplacement() {
  QString error;
  QCOMPARE(AiPatch::replacementFromAnswer(
               "<think>hm</think>Here:\n```cpp\nint x;\n```\nDone.", "y\n"),
           std::optional<QString>("int x;\n"));
  QCOMPARE(AiPatch::replacementFromAnswer("int x;\n\n", "y"),
           std::optional<QString>("int x;"));
  QVERIFY(
      !AiPatch::replacementFromAnswer("```\na\n```\n```\nb\n```", "y", &error));
  QVERIFY(!AiPatch::replacementFromAnswer("  ", "y", &error));
  QVERIFY(
      !AiPatch::replacementFromAnswer("key = [REDACTED]", "key = 1", &error));
}

void TestAiEdit::testApplyAndRevert() {
  write("a.txt", "one\ntwo\n");
  write("b.txt", "gone\n");
  AiWorkspace workspace(m_root);
  const AiPathPolicy policy(m_root);
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  AiTransaction transaction(workspace, policy, store);
  QString error;
  auto changes = AiChanges::fromJson(
      {edit("a.txt", "two", "2"),
       QJsonObject{{"path", "b.txt"}, {"delete", true}},
       QJsonObject{{"path", "new/c.txt"}, {"content", "hello\n"}}},
      workspace, policy, &error);
  QVERIFY2(changes, qPrintable(error));
  changes->title = "Test";
  // Proposing writes nothing.
  QCOMPARE(read("a.txt"), QByteArray("one\ntwo\n"));
  const auto result = transaction.apply(*changes);
  QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(read("a.txt"), QByteArray("one\n2\n"));
  QCOMPARE(read("b.txt"), QByteArray("<missing>"));
  QCOMPARE(read("new/c.txt"), QByteArray("hello\n"));
  QCOMPARE(store.list(policy.root()).size(), 1);
  for (const auto &outcome : transaction.revert(result.checkpointId))
    QCOMPARE(outcome.state, AiRevertOutcome::State::Restored);
  QCOMPARE(read("a.txt"), QByteArray("one\ntwo\n"));
  QCOMPARE(read("b.txt"), QByteArray("gone\n"));
  QCOMPARE(read("new/c.txt"), QByteArray("<missing>"));
  QVERIFY(store.load(result.checkpointId)->reverted);
}

void TestAiEdit::testRefusesStaleAndHostileChanges() {
  write("a.txt", "one\n");
  AiWorkspace workspace(m_root);
  const AiPathPolicy policy(m_root);
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  AiTransaction transaction(workspace, policy, store);
  QString error;
  for (const QJsonObject &entry :
       {edit("../x", "a", "b"), edit(".git/config", "a", "b"),
        edit("a.txt", "none", "b"), edit("a.txt", "one", "one"),
        QJsonObject{{"path", "a.txt"}},
        QJsonObject{{"path", "a.txt"}, {"content", "x"}, {"delete", true}},
        QJsonObject{{"path", "z.txt"}, {"delete", true}}})
    QVERIFY(!AiChanges::fromJson({entry}, workspace, policy, &error));
  QVERIFY(!AiChanges::fromJson(
      {edit("a.txt", "one", "1"), edit("a.txt", "one", "2")}, workspace, policy,
      &error));

  const auto changes = AiChanges::fromJson({edit("a.txt", "one", "1")},
                                           workspace, policy, &error);
  QVERIFY(changes);
  write("a.txt", "someone else\n");
  const auto result = transaction.apply(*changes);
  QVERIFY(!result.ok);
  QCOMPARE(read("a.txt"), QByteArray("someone else\n"));

  // The folder becomes a link between the proposal and the approval.
  const auto create = AiChanges::fromJson(
      {QJsonObject{{"path", "dir/n.txt"}, {"content", "x"}}}, workspace, policy,
      &error);
  QVERIFY(create);
  QDir().mkpath(m_dir->path() + "/elsewhere");
  QFile::link(m_dir->path() + "/elsewhere", m_root + "/dir");
  QVERIFY(!transaction.apply(*create).ok);
  QVERIFY(!QFile::exists(m_dir->path() + "/elsewhere/n.txt"));
}

void TestAiEdit::testFailedWriteRollsBack() {
  class Failing : public AiWorkspace {
  public:
    using AiWorkspace::AiWorkspace;
    bool write(const QString &path, const QString &text,
               const QByteArray &expected, QString *error) override {
      if (path.endsWith("b.txt")) {
        *error = "disk full.";
        return false;
      }
      return AiWorkspace::write(path, text, expected, error);
    }
  } workspace(m_root);
  write("a.txt", "a\r\n");
  write("b.txt", "b\n");
  const AiPathPolicy policy(m_root);
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  QString error;
  const auto changes =
      AiChanges::fromJson({edit("a.txt", "a", "1"), edit("b.txt", "b", "2")},
                          workspace, policy, &error);
  QVERIFY(changes);
  const auto result = AiTransaction(workspace, policy, store).apply(*changes);
  QVERIFY(!result.ok);
  QVERIFY(!result.needsRecovery);
  QCOMPARE(read("a.txt"), QByteArray("a\r\n"));
  QCOMPARE(read("b.txt"), QByteArray("b\n"));
}

void TestAiEdit::testRevertKeepsLaterEdits() {
  write("a.txt", "1\n2\n3\n4\n5\n6\n7\n8\n9\n");
  AiWorkspace workspace(m_root);
  const AiPathPolicy policy(m_root);
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  AiTransaction transaction(workspace, policy, store);
  QString error;
  const auto changes = AiChanges::fromJson({edit("a.txt", "2\n", "two\n")},
                                           workspace, policy, &error);
  const auto result = transaction.apply(*changes);
  QVERIFY(result.ok);
  write("a.txt", "1\ntwo\n3\n4\n5\n6\n7\n8\nmine\n");
  auto outcomes = transaction.revert(result.checkpointId);
  QCOMPARE(outcomes.size(), 1);
  QCOMPARE(outcomes[0].state, AiRevertOutcome::State::Merged);
  QCOMPARE(read("a.txt"), QByteArray("1\n2\n3\n4\n5\n6\n7\n8\nmine\n"));

  const auto second = AiChanges::fromJson({edit("a.txt", "2\n", "two\n")},
                                          workspace, policy, &error);
  const auto applied = transaction.apply(*second);
  write("a.txt", "1\nTWO\n3\n");
  outcomes = transaction.revert(applied.checkpointId);
  QCOMPARE(outcomes[0].state, AiRevertOutcome::State::Conflict);
  QCOMPARE(read("a.txt"), QByteArray("1\nTWO\n3\n"));
}

void TestAiEdit::testLineEndingsAndBomSurvive() {
  write("w.txt", "\xef\xbb\xbfone\r\ntwo\r\n");
  AiWorkspace workspace(m_root);
  const AiPathPolicy policy(m_root);
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  AiTransaction transaction(workspace, policy, store);
  QString error;
  const auto changes = AiChanges::fromJson({edit("w.txt", "two", "2\n3")},
                                           workspace, policy, &error);
  QVERIFY2(changes, qPrintable(error));
  const auto result = transaction.apply(*changes);
  QVERIFY(result.ok);
  QCOMPARE(read("w.txt"), QByteArray("\xef\xbb\xbfone\r\n2\r\n3\r\n"));
  transaction.revert(result.checkpointId);
  QCOMPARE(read("w.txt"), QByteArray("\xef\xbb\xbfone\r\ntwo\r\n"));
}

void TestAiEdit::testCheckpointPruning() {
  const AiCheckpointStore store(m_dir->path() + "/checkpoints");
  for (int i = 0; i < AiCheckpointStore::MaxCheckpoints + 5; ++i) {
    AiCheckpoint checkpoint;
    checkpoint.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    checkpoint.root = "r";
    checkpoint.created = QDateTime::currentDateTimeUtc();
    QString error;
    QVERIFY(store.save(checkpoint, &error));
  }
  QCOMPARE(store.list("r").size(), AiCheckpointStore::MaxCheckpoints);
  QVERIFY(!store.load("../../etc/passwd"));
}

QTEST_MAIN(TestAiEdit)
#include "test_aiedit.moc"
