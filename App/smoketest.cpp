#include "smoketest.h"

#include "ai/aichanges.h"
#include "core/editor/documenttext.h"
#include "core/textarea.h"
#include "ui/ai/aipanel.h"
#include "ui/mainwindow.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include <cstdio>

namespace {

QByteArray contents(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

SmokeTest::SmokeTest(MainWindow &window, const QString &folder,
                     const QUrl &server)
    : m_window(window), m_folder(QFileInfo(folder).absoluteFilePath()),
      m_server(server) {}

bool SmokeTest::check(const QString &what, bool ok) {
  const QString line =
      (ok ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + what;
  m_report << line;
  std::printf("%s\n", qPrintable(line));
  std::fflush(stdout);
  m_failed = m_failed || !ok;
  return ok;
}

bool SmokeTest::waitFor(const std::function<bool()> &condition, int ms) {
  QElapsedTimer clock;
  clock.start();
  while (!condition()) {
    if (clock.elapsed() > ms)
      return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  }
  return true;
}

int SmokeTest::run() {
  QDir().mkpath(m_folder);
  m_window.show();
  testEditor();
  if (!m_failed)
    testAssistant();
  QFile report(m_folder + "/smoke-report.txt");
  if (report.open(QIODevice::WriteOnly))
    report.write(m_report.join('\n').toUtf8() + '\n');
  return m_failed ? 1 : 0;
}

void SmokeTest::testEditor() {
  const QString path = m_folder + "/hello.txt";
  QFile file(path);
  if (!check("create a file",
             file.open(QIODevice::WriteOnly) && file.write("hello\n") == 6))
    return;
  file.close();
  m_window.setProjectRootPath(m_folder);
  m_window.openFileAndAddToNewTab(path);
  TextArea *editor = m_window.getCurrentTextArea();
  if (!check("open it",
             editor && documentText(editor->document()) == "hello\n"))
    return;
  editor->moveCursor(QTextCursor::End);
  editor->insertPlainText("world\n");
  check("save an edit",
        m_window.save(path) && contents(path) == "hello\nworld\n");
  editor->undo();
  check("undo", documentText(editor->document()) == "hello\n");
  editor->redo();
  check("save again", m_window.save(path));
}

void SmokeTest::testAssistant() {
  AiService &service = AiService::instance();
  AiSettings settings;
  // This scenario exercises the interactive approval path, even when a
  // fresh installation would automatically accept the edit.
  settings.autoApprove = AiSettings::AutoApprove::Nothing;
  AiConnection connection;
  connection.id = "smoke";
  connection.name = "Smoke test";
  connection.provider = "ollama";
  connection.url = m_server;
  settings.connections = {connection};
  service.setSettings(settings);
  service.check("smoke");
  if (!check("find a local model", waitFor([&]() {
               return service.status("smoke").state == AiService::State::Ready;
             })))
    return;
  const auto models = service.status("smoke").models;
  if (!check("list models", !models.isEmpty()))
    return;
  for (AiTask task : AiTasks::all())
    settings.tasks[task] = {"smoke", models.first().id};
  service.setSettings(settings);

  m_window.showAiPanel();
  AiPanel &panel = *m_window.aiPanel;
  AiConversation &chat = panel.conversation();
  panel.ask("Say hello", {}, AiConversation::Mode::Chat);
  check("chat", waitFor([&]() { return !chat.isBusy(); }) &&
                    chat.entries().last().status == AiEntry::Status::Ok &&
                    !chat.entries().last().text.isEmpty());

  const QString path = m_folder + "/hello.txt";
  int approvals = 0;
  bool untouched = false;
  const auto approvalConnection =
      connect(&panel.tools(), &AiToolHost::approvalRequested, this,
              [&](const AiApproval &approval) {
                ++approvals;
                untouched = contents(path) == "hello\nworld\n";
                panel.tools().approve(approval.id);
              });
  panel.ask("Change world to there", {}, AiConversation::Mode::Agent);
  waitFor([&]() { return !chat.isBusy(); });
  disconnect(approvalConnection);
  check("ask before writing", approvals == 1 && untouched);
  check("apply an approved edit", contents(path) == "hello\nthere\n");
  const QStringList checkpoints = chat.checkpoints();
  if (check("keep a checkpoint", checkpoints.size() == 1)) {
    const AiPathPolicy policy = panel.policy();
    AiTransaction(*m_window.m_aiWorkspace, policy, panel.checkpoints())
        .revert(checkpoints.first());
    check("revert", contents(path) == "hello\nworld\n");
  }
}
