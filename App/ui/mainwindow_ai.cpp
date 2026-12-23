#include "mainwindow.h"

#include "../ai/aidatabase.h"
#include "../ai/aidebugcontext.h"
#include "../ai/aighosttext.h"
#include "../core/editor/documentsymbols.h"
#include "../core/editor/documenttext.h"
#include "../core/lightpadtabwidget.h"
#include "../core/textarea.h"
#include "../dap/debugsession.h"
#include "../database/databasemanager.h"
#include "../definition/idefinitionprovider.h"
#include "../diagnostics/diagnosticsmanager.h"
#include "../settings/settingsmanager.h"
#include "../theme/themeengine.h"
#include "ai/aidialogs.h"
#include "ai/aipanel.h"
#include "ai/aisettingspage.h"
#include "ai/aisetupdialogs.h"
#include "deferredrestyle.h"
#include "dialogs/preferences.h"
#include "dialogs/themedmessagebox.h"
#include "dockutils.h"
#include "panels/dbglyphs.h"
#include "panels/debugpanel.h"
#include "panels/findreplacepanel.h"
#include "panels/testpanel.h"
#include "ui_mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>

namespace {
constexpr char kSetupSeenKey[] = "aiSetupSeen";
}

// The project with the editors on top: unsaved text is what the assistant
// sees, and its changes go through the editor so that Undo works.
class AiEditorWorkspace : public AiWorkspace {
public:
  explicit AiEditorWorkspace(MainWindow &window) : m_window(window) {}

  QString root() const override { return m_window.m_projectRootPath; }

  AiDocument document(const QString &path) const override {
    const QString open = openPath(path);
    TextArea *editor =
        open.isEmpty() ? nullptr : m_window.findEditorTab(open).editor;
    if (!editor || editor->isFilePreview())
      return AiWorkspace::document(path);
    AiDocument document;
    document.path = path;
    document.exists = true;
    document.open = true;
    document.modified = editor->changesUnsaved();
    document.text = documentText(editor->document());
    document.revision = AiPatch::revision(document.text);
    return document;
  }

  bool write(const QString &path, const QString &text,
             const QByteArray &expected, QString *error) override {
    const QString open = openPath(path);
    const AiDocument current = document(path);
    if (!isAt(current, expected, error))
      return false;
    const auto refuse = [error](const QString &message) {
      if (error)
        *error = message;
      return false;
    };
    if (m_window.findReplacePanel && m_window.findReplacePanel->isBusy())
      return refuse(MainWindow::tr("A replacement batch is running."));
    if (current.modified) {
      // The user decides when their unsaved work is saved.
      TextArea *editor = m_window.findEditorTab(open).editor;
      if (editor->isReadOnly())
        return refuse(MainWindow::tr("The editor is read-only."));
      MainWindow::replaceEditorText(editor, text);
      return true;
    }
    if (!AiWorkspace::write(path, text, expected, error))
      return false;
    if (!open.isEmpty()) {
      m_window.reloadOpenFileFromDisk(open);
      m_window.notifyDiagnosticsFileSaved(open);
    }
    if (m_window.testPanel)
      m_window.testPanel->notifyFileSaved(path);
    return true;
  }

  bool remove(const QString &path, const QByteArray &expected,
              QString *error) override {
    const QString open = openPath(path);
    const AiDocument current = document(path);
    if (!isAt(current, expected, error))
      return false;
    if (current.modified) {
      if (error)
        *error = MainWindow::tr("%1 has unsaved changes.")
                     .arg(QFileInfo(path).fileName());
      return false;
    }
    if (!AiWorkspace::remove(path, expected, error))
      return false;
    if (!open.isEmpty())
      m_window.closeTabPage(open);
    return true;
  }

  QList<LspDiagnostic> diagnostics(const QString &path) const override {
    if (!m_window.m_diagnosticsManager)
      return {};
    const QString open = openPath(path);
    return m_window.m_diagnosticsManager->diagnosticsForFile(
        open.isEmpty() ? path : open);
  }

  QStringList filesWithDiagnostics() const override {
    QStringList files;
    if (!m_window.m_diagnosticsManager)
      return files;
    for (const QString &uri : m_window.m_diagnosticsManager->allUris()) {
      const QUrl url(uri);
      files << (url.isLocalFile() ? url.toLocalFile() : uri);
    }
    return files;
  }

  QString languageOf(const QString &path) const override {
    const QString language = m_window.effectiveLanguageIdForFile(path);
    return language.isEmpty() ? AiWorkspace::languageOf(path) : language;
  }

private:
  // Tabs keep the path the user opened, which may go through a link.
  QString openPath(const QString &path) const {
    if (!m_window.editorTabs(path).isEmpty())
      return path;
    const QString real = QFileInfo(path).canonicalFilePath();
    if (real.isEmpty())
      return {};
    for (LightpadTabWidget *tabs : m_window.allTabWidgets()) {
      for (int i = 0; tabs && i < tabs->count(); ++i) {
        const QString tab = tabs->getFilePath(i);
        if (!tab.isEmpty() && QFileInfo(tab).canonicalFilePath() == real &&
            !m_window.editorTabs(tab).isEmpty())
          return tab;
      }
    }
    return {};
  }

  MainWindow &m_window;
};

void MainWindow::setupAiMenu() {
  AiService &service = AiService::instance();
  m_aiWorkspace = std::make_shared<AiEditorWorkspace>(*this);

  m_aiMenu = new QMenu(tr("AI"), this);
  m_aiMenu->setObjectName("menuAi");
  m_aiToggleAction = m_aiMenu->addAction(tr("AI Assistant"));
  m_aiToggleAction->setCheckable(true);
  m_aiToggleAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
  connect(m_aiToggleAction, &QAction::triggered, this, [this]() {
    ensureAiPanel();
    if (DockUtils::isInFront(aiDock))
      aiDock->hide();
    else
      showAiPanel();
    syncViewToggleActionStates();
  });
  m_aiMenu->addSeparator();
  QAction *edit = m_aiMenu->addAction(tr("Edit Selection or File…"), this,
                                      [this]() { editWithAi(); });
  edit->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_E));
  m_aiMenu->addAction(tr("Edit Current Symbol…"), this,
                      [this]() { editWithAi(QString(), true); });
  m_aiMenu->addAction(tr("Explain Selection"), this,
                      &MainWindow::explainSelectionWithAi);
  m_aiMenu->addAction(tr("Add Selection to Chat"), this,
                      &MainWindow::addSelectionToAiChat);
  QAction *model = m_aiMenu->addAction(tr("Switch Model…"), this, [this]() {
    showAiPanel();
    // The dock may only just have been created.
    QTimer::singleShot(0, aiPanel, &AiPanel::chooseModel);
  });
  model->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M));
  QAction *suggest = m_aiMenu->addAction(tr("Suggest Code at Cursor"), this,
                                         &MainWindow::suggestWithAi);
  suggest->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Backslash));
  m_aiExplainStopAction = m_aiMenu->addAction(tr("Explain This Failure…"), this,
                                              &MainWindow::explainStopWithAi);
  m_aiExplainStopAction->setToolTip(
      tr("Asks about the place where the debugger has stopped. You see what "
         "is sent first."));
  m_aiExplainStopAction->setEnabled(false);
  m_aiMenu->addSeparator();
  m_aiMenu->addAction(tr("Set Up Local AI…"), this, &MainWindow::setupLocalAi);
  m_aiMenu->addAction(tr("Model Workbench…"), this, [this]() {
    auto *dialog = new AiWorkbenchDialog(AiService::instance(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
  });
  m_aiMenu->addAction(tr("AI Preferences…"), this,
                      &MainWindow::showAiPreferences);
  if (QAction *before = ui->menuHelp ? ui->menuHelp->menuAction() : nullptr)
    menuBar()->insertMenu(before, m_aiMenu);
  else
    menuBar()->addMenu(m_aiMenu);

  m_aiStatusButton = new QToolButton(this);
  m_aiStatusButton->setObjectName("aiStatusButton");
  m_aiStatusButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_aiStatusButton->setAutoRaise(true);
  m_aiStatusButton->setCursor(Qt::PointingHandCursor);
  connect(m_aiStatusButton, &QToolButton::clicked, this, [this]() {
    if (AiService::instance().settings().connections.isEmpty())
      setupLocalAi();
    else
      showAiPanel();
  });
  if (auto *layout =
          qobject_cast<QHBoxLayout *>(ui->backgroundBottom->layout()))
    layout->insertWidget(qMax(0, layout->count() - 1), m_aiStatusButton);
  else
    statusBar()->addPermanentWidget(m_aiStatusButton);
  connect(&service, &AiService::settingsChanged, this,
          &MainWindow::updateAiStatusChip);
  connect(&service, &AiService::statusChanged, this,
          &MainWindow::updateAiStatusChip);
  connect(&service, &AiService::activityChanged, this,
          &MainWindow::updateAiStatusChip);
  updateAiStatusChip();

  // Suggestions are attached to an editor when it is first used.
  connect(qApp, &QApplication::focusChanged, this,
          [this](QWidget *, QWidget *now) {
            if (auto *editor = qobject_cast<TextArea *>(now))
              ghostTextFor(editor);
          });

  m_aiDebugCollector = new AiDebugCollector(this);
  auto &sessions = DebugSessionManager::instance();
  const auto follow = [this]() {
    const DebugSession *session =
        DebugSessionManager::instance().focusedSession();
    m_aiDebugCollector->setClient(session ? session->client() : nullptr,
                                  session ? session->name() : QString());
  };
  connect(&sessions, &DebugSessionManager::focusedSessionChanged, this, follow);
  connect(&sessions, &DebugSessionManager::sessionStarted, this, follow);
  connect(&sessions, &DebugSessionManager::sessionTerminated, this, follow);
  connect(m_aiDebugCollector, &AiDebugCollector::stoppedChanged, this,
          &MainWindow::updateAiDebugState);
}

AiPathPolicy MainWindow::aiPolicy() const {
  const AiSettings &settings = AiService::instance().settings();
  AiPathPolicy::Options options;
  options.exclude = settings.contextExclude;
  options.include = settings.contextInclude;
  options.allowSensitive = settings.allowedSensitive;
  return AiPathPolicy(m_projectRootPath, options);
}

bool MainWindow::mayUseWithAi(const QString &path, QString *why) const {
  const AiPathPolicy policy = aiPolicy();
  if (path.isEmpty())
    return true;
  QString message;
  if (policy.hasProject()) {
    const auto target = policy.resolve(path, AiPathPolicy::Access::Read);
    using Reason = AiPathPolicy::Reason;
    if (target.reason == Reason::Sensitive ||
        target.reason == Reason::Protected || target.reason == Reason::Excluded)
      message = target.message;
  }
  // Also for files the user opened from elsewhere.
  if (message.isEmpty() && policy.isSensitive(QFileInfo(path).fileName()))
    message = tr("%1 looks like it holds credentials, so it is not sent to a "
                 "model.")
                  .arg(QFileInfo(path).fileName());
  if (why)
    *why = message;
  return message.isEmpty();
}

void MainWindow::updateAiStatusChip() {
  if (!m_aiStatusButton)
    return;
  const AiService &service = AiService::instance();
  const AiSettings &settings = service.settings();
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  // Offered once; the menu has it afterwards.
  const bool offer =
      settings.connections.isEmpty() &&
      !SettingsManager::instance().getValue(kSetupSeenKey, false).toBool();
  m_aiStatusButton->setVisible(offer || !settings.connections.isEmpty());
  m_aiStatusButton->setStyleSheet(
      QStringLiteral("QToolButton { color: %1; padding: 0 8px; font-size: "
                     "12px; border: none; background: transparent; }"
                     "QToolButton:hover { color: %2; }")
          .arg(colors.textSecondary.name(), colors.textPrimary.name()));
  if (settings.connections.isEmpty()) {
    m_aiStatusButton->setIcon(DbGlyphs::dot(colors.textMuted, 14));
    m_aiStatusButton->setText(tr("Set Up AI"));
    m_aiStatusButton->setToolTip(
        tr("Use a model that runs on this computer. No account is needed."));
    return;
  }
  const auto selected = service.taskModel(AiTask::Chat);
  const auto status = service.status(selected.connectionId);
  const AiConnection *connection = settings.connection(selected.connectionId);
  const bool remote = connection && !connection->isLoopback();
  const QString problem = service.problem(AiTask::Chat);
  QColor color = colors.textMuted;
  if (!problem.isEmpty() || status.state == AiService::State::Failed)
    color = colors.statusError;
  else if (service.activeRequests() > 0)
    color = colors.accentPrimary;
  else if (status.state == AiService::State::Ready)
    color = colors.statusSuccess;
  QString text = selected.isSet() ? selected.model.section('/', -1).left(28)
                                  : tr("AI: no model");
  if (remote)
    text += tr(" (remote)");
  m_aiStatusButton->setIcon(DbGlyphs::dot(color, 14));
  m_aiStatusButton->setText(text);
  QStringList lines;
  for (AiTask task : AiTasks::all())
    lines << QStringLiteral("%1: %2").arg(AiTasks::displayName(task),
                                          service.describeTask(task));
  lines << (settings.offlineOnly
                ? tr("Offline only: nothing is sent to another computer.")
                : tr("Servers on other computers are allowed."));
  if (!problem.isEmpty())
    lines << problem;
  else if (status.state == AiService::State::Failed)
    lines << status.message;
  m_aiStatusButton->setToolTip(
      lines.join('\n').toHtmlEscaped().replace('\n', QLatin1String("<br>")));
}

void MainWindow::ensureAiPanel() {
  if (aiDock)
    return;
  AiPanel::Hooks hooks;
  hooks.selection = [this]() {
    AiPanel::Selection selection;
    TextArea *editor = getCurrentTextArea();
    if (!editor || editor->isFilePreview())
      return selection;
    const QTextCursor cursor = editor->textCursor();
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const QString text = documentText(editor->document());
    selection.document.path = editor->resolveFilePath();
    selection.document.text = text;
    selection.document.revision = AiPatch::revision(text);
    selection.document.exists = true;
    selection.document.open = true;
    selection.document.modified = editor->changesUnsaved();
    selection.text = text.mid(start, end - start);
    selection.startLine =
        editor->document()->findBlock(start).blockNumber() + 1;
    // A selection that ends at the start of a line does not include it.
    selection.endLine =
        editor->document()->findBlock(qMax(start, end - 1)).blockNumber() + 1;
    return selection;
  };
  hooks.position = [this]() -> QPair<QString, int> {
    TextArea *editor = getCurrentTextArea();
    if (!editor || editor->isFilePreview())
      return {};
    return {editor->resolveFilePath(), editor->textCursor().blockNumber() + 1};
  };
  hooks.databases = &DatabaseManager::instance();
  aiPanel = new AiPanel(AiService::instance(), *m_aiWorkspace, hooks, this);
  connect(aiPanel, &AiPanel::openLocationRequested, this,
          [this](const QString &path, int line) {
            DefinitionTarget target;
            target.filePath = path;
            target.line = qMax(1, line);
            target.column = 0;
            jumpToTarget(target);
          });
  connect(aiPanel, &AiPanel::insertRequested, this,
          [this](const QString &code) {
            TextArea *editor = getCurrentTextArea();
            if (!editor || editor->isReadOnly()) {
              statusBar()->showMessage(tr("There is no editor to insert into."),
                                       5000);
              return;
            }
            editor->textCursor().insertText(code);
            editor->setFocus();
          });
  connect(aiPanel, &AiPanel::editRequested, this,
          [this](const QString &code) { editWithAi(code); });
  connect(aiPanel, &AiPanel::sqlRequested, this, [this](const QString &sql) {
    const DbConnection *database =
        DatabaseManager::instance().activeConnection();
    openSqlInEditor(
        tr("Draft"),
        AiDatabase::draft(sql, database ? database->profile().name : QString(),
                          database ? database->profile().engine
                                   : DbEngine::Sqlite));
    statusBar()->showMessage(
        database ? tr("Draft for \"%1\". It does not run until you run it.")
                       .arg(database->profile().name)
                 : tr("No database is selected. The draft is not tied to one."),
        8000);
  });
  connect(aiPanel, &AiPanel::settingsRequested, this,
          &MainWindow::showAiPreferences);
  connect(aiPanel, &AiPanel::setupRequested, this, &MainWindow::setupLocalAi);
  DeferredRestyle::apply(
      aiPanel, QStringLiteral("theme"),
      [w = aiPanel, theme = getTheme(), font = settings.mainFont] {
        w->applyTheme(theme);
        w->setContentFont(font);
      });

  aiDock = new QDockWidget(tr("AI Assistant"), this);
  aiDock->setObjectName("aiDock");
  DockUtils::configureToolPanelDock(aiDock);
  aiDock->setWidget(aiPanel);
  updateInspectionFonts();
  addDockWidget(Qt::RightDockWidgetArea, aiDock);
  if (sourceControlDock &&
      dockWidgetArea(sourceControlDock) == Qt::RightDockWidgetArea)
    tabifyDockWidget(sourceControlDock, aiDock);
  trackDockLayoutChanges(aiDock);
  aiDock->hide();
  connect(aiDock, &QDockWidget::visibilityChanged, this,
          [this](bool) { syncViewToggleActionStates(); });
}

void MainWindow::showAiPanel() {
  ensureAiPanel();
  revealRightDock(aiDock, 420);
  aiPanel->focusInput();
}

void MainWindow::setupLocalAi() {
  SettingsManager::instance().setValue(kSetupSeenKey, true);
  SettingsManager::instance().saveSettings();
  updateAiStatusChip();
  auto *dialog = new AiSetupDialog(AiService::instance(), this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->open();
}

QWidget *MainWindow::createAiSettingsPage(QWidget *parent) {
  ensureAiPanel();
  return new AiSettingsPage(AiService::instance(), &aiPanel->tools(),
                            &aiPanel->extensions(), parent);
}

void MainWindow::showAiPreferences() {
  on_actionPreferences_triggered();
  if (preferences) {
    preferences->showAiPage();
    preferences->show();
    preferences->raise();
  }
}

// --- Editor ----------------------------------------------------------------

AiGhostText *MainWindow::ghostTextFor(TextArea *editor) {
  bool inTab = false;
  for (LightpadTabWidget *tabs : allTabWidgets())
    inTab = inTab || (tabs && tabs->isAncestorOf(editor));
  if (!inTab)
    return nullptr;
  if (auto *known = editor->findChild<AiGhostText *>(
          QString(), Qt::FindDirectChildrenOnly))
    return known;
  auto *ghost = new AiGhostText(editor, AiService::instance());
  ghost->setParent(editor);
  ghost->setFileFilter(
      [this](const QString &path) { return mayUseWithAi(path); });
  connect(ghost, &AiGhostText::failed, this, [this](const QString &message) {
    statusBar()->showMessage(tr("Suggestion: %1").arg(message), 6000);
  });
  connect(ghost, &AiGhostText::loading, this, [this]() {
    statusBar()->showMessage(tr("Loading the model for suggestions…"), 6000);
  });
  return ghost;
}

void MainWindow::suggestWithAi() {
  TextArea *editor = getCurrentTextArea();
  if (!editor)
    return;
  QString why = AiService::instance().problem(AiTask::Completion);
  if (why.isEmpty())
    mayUseWithAi(editor->resolveFilePath(), &why);
  if (!why.isEmpty()) {
    statusBar()->showMessage(why, 8000);
    return;
  }
  if (AiGhostText *ghost = ghostTextFor(editor))
    ghost->trigger();
}

void MainWindow::addSelectionToAiChat() {
  showAiPanel();
  aiPanel->attachSelection();
}

void MainWindow::explainSelectionWithAi() {
  ensureAiPanel();
  TextArea *editor = getCurrentTextArea();
  if (!editor || !editor->textCursor().hasSelection()) {
    statusBar()->showMessage(tr("Select some code first."), 5000);
    return;
  }
  const QTextCursor cursor = editor->textCursor();
  const QTextDocument *document = editor->document();
  AiDocument source;
  source.path = editor->resolveFilePath();
  source.text = documentText(document);
  source.revision = AiPatch::revision(source.text);
  source.exists = true;
  source.modified = editor->changesUnsaved();
  const AiPathPolicy policy = aiPolicy();
  AiContextBuilder context = aiPanel->builder(policy);
  context.addSelection(
      source,
      source.text.mid(cursor.selectionStart(),
                      cursor.selectionEnd() - cursor.selectionStart()),
      document->findBlock(cursor.selectionStart()).blockNumber() + 1,
      document->findBlock(cursor.selectionEnd() - 1).blockNumber() + 1);
  revealRightDock(aiDock, 420);
  aiPanel->ask(
      tr("Explain what this code does, and point out anything that looks "
         "wrong."),
      context.build(AiService::instance().promptBudget(AiTask::Chat) - 400),
      AiConversation::Mode::Chat);
}

void MainWindow::editWithAi(const QString &proposal, bool symbol) {
  TextArea *editor = getCurrentTextArea();
  if (!editor || editor->isReadOnly() || editor->isFilePreview()) {
    statusBar()->showMessage(tr("There is no text to edit here."), 5000);
    return;
  }
  const QString path = editor->resolveFilePath();
  QString why;
  if (proposal.isEmpty() && !mayUseWithAi(path, &why)) {
    ThemedMessageBox::information(this, tr("Edit with AI"),
                                  why.toHtmlEscaped());
    return;
  }
  const QTextDocument *document = editor->document();
  QTextCursor cursor = editor->textCursor();
  const QString name =
      path.isEmpty() ? tr("Untitled") : QFileInfo(path).fileName();

  AiEditDialog::Target target;
  target.text = documentText(document);
  target.relative = name;
  if (!path.isEmpty() && !m_projectRootPath.isEmpty()) {
    const auto resolved = aiPolicy().resolve(path, AiPathPolicy::Access::Read);
    if (!resolved.relative.isEmpty())
      target.relative = resolved.relative;
  }
  target.language = editor->language();
  if (symbol) {
    const auto symbols =
        DocumentSymbols::scan(target.text, m_aiWorkspace->languageOf(path));
    int first = -1;
    int next = -1;
    for (const auto &entry : symbols) {
      if (entry.line <= cursor.blockNumber())
        first = entry.line;
      else if (next < 0)
        next = entry.line;
    }
    if (first < 0) {
      statusBar()->showMessage(tr("No symbol was found at the cursor."), 5000);
      return;
    }
    QTextBlock last = next >= 0 ? document->findBlockByNumber(next - 1)
                                : document->lastBlock();
    while (last.blockNumber() > first && last.text().trimmed().isEmpty())
      last = last.previous();
    cursor.setPosition(document->findBlockByNumber(first).position());
    cursor.setPosition(last.position() + last.length() - 1,
                       QTextCursor::KeepAnchor);
  }
  if (cursor.hasSelection()) {
    target.start = cursor.selectionStart();
    target.length = cursor.selectionEnd() - target.start;
    target.title =
        tr("%1, lines %2-%3")
            .arg(name)
            .arg(document->findBlock(target.start).blockNumber() + 1)
            .arg(document->findBlock(cursor.selectionEnd() - 1).blockNumber() +
                 1);
  } else if (!proposal.isEmpty()) {
    // A snippet from the chat rarely is the whole file.
    target.start = cursor.position();
    target.title = tr("%1, at the cursor").arg(name);
  } else {
    target.length = target.text.size();
    target.title = tr("%1, whole file").arg(name);
  }

  const auto apply = [editor = QPointer<TextArea>(editor),
                      before = target.text](const AiPatch::TextEdit &edit,
                                            QString *error) {
    if (!editor || documentText(editor->document()) != before) {
      *error = tr("The text has changed since you asked, so nothing was "
                  "applied. Try again.");
      return false;
    }
    QTextCursor change(editor->document());
    change.beginEditBlock();
    change.setPosition(edit.start);
    change.setPosition(edit.start + edit.length, QTextCursor::KeepAnchor);
    change.insertText(edit.text);
    change.endEditBlock();
    editor->setTextCursor(change);
    editor->setFocus();
    return true;
  };
  // Not modal: the user may look things up, and a change is noticed.
  auto *dialog = new AiEditDialog(AiService::instance(), target, apply, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  if (!proposal.isEmpty())
    dialog->propose(proposal);
  dialog->show();
}

// --- Debugging -------------------------------------------------------------

void MainWindow::updateAiDebugState() {
  m_aiExplainStopAction->setEnabled(m_aiDebugCollector->isStopped());
  if (aiPanel && m_aiDebugSnapshot)
    aiPanel->setNotice(
        m_aiDebugCollector->isCurrent(*m_aiDebugSnapshot)
            ? tr("About the current stop of %1.")
                  .arg(m_aiDebugSnapshot->session)
            : tr("The program has moved on. This is about an earlier stop "
                 "of %1.")
                  .arg(m_aiDebugSnapshot->session));
}

void MainWindow::explainStopWithAi() {
  if (!m_aiDebugCollector->isStopped()) {
    statusBar()->showMessage(tr("The debugger has not stopped."), 5000);
    return;
  }
  m_aiDebugCollector->collect(
      debugPanel ? debugPanel->currentFrameId() : 0,
      [this](const AiDebugSnapshot &snapshot, const QString &error) {
        // This runs while the debug client handles a message, which is no
        // place for a dialog.
        QMetaObject::invokeMethod(
            this,
            [this, snapshot, error]() {
              if (error.isEmpty())
                askAboutStop(snapshot);
              else
                statusBar()->showMessage(error, 8000);
            },
            Qt::QueuedConnection);
      });
}

void MainWindow::askAboutStop(const AiDebugSnapshot &snapshot) {
  ensureAiPanel();
  const AiPathPolicy policy = aiPolicy();
  const auto build = [&](bool includeSensitive) {
    AiContextBuilder context = aiPanel->builder(policy);
    context.addText(tr("Debugger state"),
                    snapshot.text(m_aiDebugCollector->isCurrent(snapshot),
                                  includeSensitive, policy));
    int sources = 0;
    for (const DapStackFrame &frame : snapshot.frames) {
      if (sources == 3)
        break;
      // Library code is outside the project and stays out.
      if (frame.line > 0 &&
          policy.resolve(frame.source.path, AiPathPolicy::Access::Read).ok()) {
        context.addFile(frame.source.path, qMax(1, frame.line - 30),
                        frame.line + 15);
        ++sources;
      }
    }
    return context.build(AiService::instance().promptBudget(AiTask::Chat) -
                         600);
  };
  const int hidden = snapshot.sensitiveCount();
  AiContextDialog dialog(
      build, AiService::instance().describeTask(AiTask::Chat),
      hidden > 0
          ? tr("Include %n value(s) that look sensitive", nullptr, hidden)
          : QString(),
      true, this);
  if (dialog.exec() != QDialog::Accepted)
    return;
  if (!m_aiDebugCollector->isCurrent(snapshot)) {
    statusBar()->showMessage(
        tr("The program has moved on, so nothing was sent."), 8000);
    return;
  }
  m_aiDebugSnapshot = std::make_shared<AiDebugSnapshot>(snapshot);
  revealRightDock(aiDock, 420);
  aiPanel->ask(
      tr("The debugger stopped here. Give the most likely causes, the "
         "best supported first, each with the file and line it is "
         "about. Say what I could check to tell them apart, and show a "
         "fix as a code block if one is clear."),
      dialog.bundle(), AiConversation::Mode::Chat);
  updateAiDebugState();
}

// --- Tests and databases ---------------------------------------------------

void MainWindow::repairTestWithAi(const AiTestTarget &target,
                                  const TestResult &failure) {
  ensureAiPanel();
  revealRightDock(aiDock, 420);
  aiPanel->repairTest(target, failure);
}

void MainWindow::attachResultToAiChat(const DbResultSet &rows) {
  showAiPanel();
  DbStatementResult result;
  result.resultSets = {rows};
  aiPanel->attachText(
      tr("Query result (%n row(s))", nullptr, int(rows.rows.size())),
      AiDatabase::resultText(result, 100));
}
