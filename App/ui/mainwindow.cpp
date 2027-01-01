#include "../ai/aiservice.h"
#include "../core/documentrecovery.h"
#include "../language/editorintelligence.h"
#include "ai/aipanel.h"
#include "mainwindow_internal.h"
#include "panels/databasepanel.h"
#include "panels/vimsession.h"
#include <QCryptographicHash>
#include <QDataStream>

namespace {
QString normalizeEditorTextForSave(const QString &filePath,
                                   const QString &languageId, QString content,
                                   int tabWidth) {
  const auto &settings = SettingsManager::instance();
  if (settings.getValue("trimTrailingWhitespace", false).toBool()) {
    // Match only the start of each run, even on very long indented lines.
    static const QRegularExpression trailing(
        QStringLiteral(R"((?<![ \t])[ \t]+$)"),
        QRegularExpression::MultilineOption);
    content.remove(trailing);
  }
  if (settings.getValue("insertFinalNewline", false).toBool() &&
      !content.isEmpty() && !content.endsWith('\n'))
    content += '\n';

  if (LanguageCatalog::normalize(languageId) == "py") {
    return FileManager::expandTabsToSpaces(content, tabWidth);
  }
  return FileManager::normalizeContentForSave(filePath, content, tabWidth);
}

void replaceEditorContentsKeepingUndo(TextArea *area, const QString &text) {
  if (documentText(area->document()) == text)
    return;
  // Preserve the caret and selection by line and column. Trimming earlier
  // lines changes the absolute offsets of everything after them.
  auto caret = area->textCursor();
  const int line = caret.blockNumber();
  const int column = caret.positionInBlock();
  caret.setPosition(caret.anchor());
  const int anchorLine = caret.blockNumber();
  const int anchorColumn = caret.positionInBlock();
  const int vertical = area->verticalScrollBar()->value();
  const int horizontal = area->horizontalScrollBar()->value();
  QTextCursor edit(area->document());
  edit.beginEditBlock();
  edit.select(QTextCursor::Document);
  edit.insertText(text);
  edit.endEditBlock();
  auto restored =
      cursorAtLineColumn(area->document(), anchorLine, anchorColumn);
  restored.setPosition(
      cursorAtLineColumn(area->document(), line, column).position(),
      QTextCursor::KeepAnchor);
  area->setTextCursor(restored);
  area->verticalScrollBar()->setValue(vertical);
  area->horizontalScrollBar()->setValue(horizontal);
}

// Set on an editor with unsaved edits whose file was saved from another pane.
constexpr char kStaleEditorProperty[] = "lightpadStaleEditor";

void markEditorSaved(TextArea *area) {
  area->removeIconUnsaved();
  area->setProperty(kStaleEditorProperty, {});
}
} // namespace

void MainWindow::replaceEditorText(TextArea *editor, const QString &text) {
  replaceEditorContentsKeepingUndo(editor, text);
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow), font(QApplication::font()) {
  QApplication::instance()->installEventFilter(this);
  ui->setupUi(this);
  setDockOptions(DockUtils::mainWindowDockOptions());
  setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
  setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
  ui->menubar->setNativeMenuBar(false);
  ui->actionNew_File->setShortcut(QKeySequence::New);
  ui->actionNew_File->setShortcutContext(Qt::ApplicationShortcut);
  ui->actionFind_in_file->setShortcut(QKeySequence::Find);
  ui->actionFind_in_file->setShortcutContext(Qt::ApplicationShortcut);
  ui->actionReplace_in_file->setShortcut(QKeySequence::Replace);
  ui->actionReplace_in_file->setShortcutContext(Qt::ApplicationShortcut);
  connect(ui->actionSave_All, &QAction::triggered, this,
          [this]() { saveModifiedFiles(SaveScope::AllEditors); });
  ui->actionFind_in_project->setShortcut(QKeySequence("Ctrl+Alt+F"));
  ui->actionReplace_in_project->setShortcut(QKeySequence("Ctrl+Shift+H"));
  ui->actionOpen_File->setShortcut(QKeySequence::Open);
  ui->actionQuit->setShortcut(QKeySequence("Ctrl+Q"));
  ui->actionReset_Font_Size->setShortcut(QKeySequence("Ctrl+0"));
  connect(ui->actionVim_Setup, &QAction::triggered, this,
          [this]() { showVimSetup(); });
  connect(ui->actionOpen_in_Vim, &QAction::triggered, this,
          [this]() { openVimSession(false); });
  connect(ui->actionOpen_in_Neovim, &QAction::triggered, this,
          [this]() { openVimSession(true); });
  connect(ui->actionLaTeX_Build, &QAction::triggered, this,
          &MainWindow::previewLatexDocument);
  if (ui->actionEdit_Test_Configurations) {
    connect(ui->actionEdit_Test_Configurations, &QAction::triggered, this,
            &MainWindow::openTestConfigurationDialog);
  }
  if (ui->menuView) {
    connect(ui->menuView, &QMenu::aboutToShow, this,
            &MainWindow::syncViewToggleActionStates);
  }
  for (QMenu *menu : {ui->menuRun, ui->menuDebug}) {
    if (menu) {
      connect(menu, &QMenu::aboutToShow, this,
              &MainWindow::refreshLaunchButtons);
    }
  }
  if (ui->testButton) {
    connect(ui->testButton, &QToolButton::clicked, this,
            &MainWindow::runTestsForCurrentContext);
  }
  ensureFileTreeModel();
  connect(&RunTemplateManager::instance(),
          &RunTemplateManager::assignmentChanged, this,
          [this](const QString &) { updatePythonEnvironmentLabel(); });

  // Shown when the panels are in place, see restoreSessionUiState().
  setWindowState(windowState() | Qt::WindowMaximized);

  auto layout = qobject_cast<QVBoxLayout *>(ui->centralwidget->layout());
  if (layout) {
    int tabIndex = layout->indexOf(ui->tabWidget);
    layout->removeWidget(ui->tabWidget);
    m_splitEditorContainer =
        new SplitEditorContainer(ui->centralwidget, ui->tabWidget);
    m_splitEditorContainer->setSizePolicy(QSizePolicy::Expanding,
                                          QSizePolicy::Expanding);
    layout->insertWidget(tabIndex >= 0 ? tabIndex : 0, m_splitEditorContainer);
    layout->setStretch(layout->indexOf(m_splitEditorContainer), 1);
    layout->setStretch(layout->indexOf(ui->backgroundBottom), 0);
    connect(m_splitEditorContainer, &SplitEditorContainer::currentGroupChanged,
            this, [this](LightpadTabWidget *tabWidget) {
              updateTabWidgetContext(
                  tabWidget, tabWidget ? tabWidget->currentIndex() : -1);
            });
    connect(m_splitEditorContainer, &SplitEditorContainer::splitCountChanged,
            this, [this](int) {
              for (LightpadTabWidget *tabWidget : allTabWidgets()) {
                setupTabWidgetConnections(tabWidget);
                applyTabWidgetTheme(tabWidget);
              }
            });
  }

  if (m_splitEditorContainer)
    m_splitEditorContainer->setMainWindow(this);
  else
    ui->tabWidget->setMainWindow(this);
  ui->magicButton->setIconSize(0.8 * ui->magicButton->size());
  if (ui->testButton) {
    ui->testButton->setIconSize(0.8 * ui->testButton->size());
  }
  ui->debugButton->setIconSize(0.8 * ui->debugButton->size());

  recentFilesManager = new RecentFilesManager(this);

  setupNavigationHistory();

  setupAutoSave();
  setupOpenFileWatcher();

  setupDiagnostics();
  setupSymbolNavigation();

  setupCompletionSystem();

  setupTabWidget();
  setupNavigationMenus();
  setupDatabaseMenu();
  setupAiMenu();
  setupBackendMenu();
  setupEditorIntelligence();
  setupCommandPalette();
  setupBreadcrumb();

  for (QAction *menuAction : menuBar()->actions()) {
    if (QMenu *menu = menuAction->menu()) {
      connect(menu, &QMenu::aboutToHide, this, [this]() {
        QTimer::singleShot(0, this, [this]() {
          if (!QApplication::activePopupWidget()) {
            menuBar()->setActiveAction(nullptr);
          }
        });
      });
    }
  }
  setupGitIntegration();
  ensureDebugPanel();
  TestConfigurationManager::instance().loadTemplates();

  if (ui->testButton) {
    ui->testButton->setIcon(
        style()->standardIcon(QStyle::SP_FileDialogContentsView));
    m_testTargetMenu = new QMenu(ui->testButton);
    ui->testButton->setMenu(m_testTargetMenu);
    ui->testButton->setPopupMode(QToolButton::MenuButtonPopup);
    ui->testButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ui->testButton->setMinimumWidth(150);
    connect(m_testTargetMenu, &QMenu::aboutToShow, this,
            &MainWindow::rebuildTestTargetMenu);
  }
  connect(&TestConfigurationManager::instance(),
          &TestConfigurationManager::templatesLoaded, this,
          &MainWindow::refreshTestTargetButton);
  connect(&TestConfigurationManager::instance(),
          &TestConfigurationManager::configurationsChanged, this,
          &MainWindow::refreshTestTargetButton);
  refreshTestTargetButton();

  if (ui->actionRun_file_name) {

    ui->actionRun_file_name->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F5));
    ui->actionRun_file_name->setShortcutContext(Qt::ApplicationShortcut);
  }

  // Run and Debug share one launch target; both arrows open the same menu.
  if (ui->runButton) {
    m_runTargetMenu = new QMenu(ui->runButton);
    m_runTargetMenu->setTitle(tr("Launch Target"));
    ui->runButton->setMenu(m_runTargetMenu);
    ui->runButton->setPopupMode(QToolButton::MenuButtonPopup);
    ui->runButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ui->runButton->setMinimumWidth(150);
    connect(m_runTargetMenu, &QMenu::aboutToShow, this,
            [this]() { populateLaunchMenu(m_runTargetMenu); });
    if (ui->menuRun) {
      ui->menuRun->addSeparator();
      ui->menuRun->addMenu(m_runTargetMenu);
    }
  }
  m_debugTargetMenu = new QMenu(ui->debugButton);
  m_debugTargetMenu->setTitle(tr("Launch Target"));
  ui->debugButton->setMenu(m_debugTargetMenu);
  ui->debugButton->setPopupMode(QToolButton::MenuButtonPopup);
  ui->debugButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  connect(m_debugTargetMenu, &QMenu::aboutToShow, this,
          [this]() { populateLaunchMenu(m_debugTargetMenu); });

  const auto refreshLaunch = [this]() {
    invalidateRunTargetCache();
    refreshLaunchButtons();
  };
  connect(&RunTemplateManager::instance(), &RunTemplateManager::templatesLoaded,
          this, refreshLaunch);
  connect(&RunTemplateManager::instance(),
          &RunTemplateManager::assignmentChanged, this, refreshLaunch);
  connect(&DebugConfigurationManager::instance(),
          &DebugConfigurationManager::configurationsChanged, this,
          &MainWindow::refreshLaunchButtons);
  refreshLaunchButtons();

  const auto saveBreakpoints = []() {
    if (!BreakpointManager::instance().lightpadBreakpointsPath().isEmpty()) {
      BreakpointManager::instance().saveToLightpadDir();
    }
  };
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointAdded,
          this, [saveBreakpoints](const Breakpoint &) { saveBreakpoints(); });
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointRemoved,
          this,
          [saveBreakpoints](int, const QString &, int) { saveBreakpoints(); });
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointChanged,
          this, [saveBreakpoints](const Breakpoint &) { saveBreakpoints(); });
  connect(&BreakpointManager::instance(),
          &BreakpointManager::allBreakpointsCleared, this,
          [saveBreakpoints]() { saveBreakpoints(); });
  m_breakpointSaveTimer.setSingleShot(true);
  m_breakpointSaveTimer.setInterval(500);
  connect(&m_breakpointSaveTimer, &QTimer::timeout, this, saveBreakpoints);
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointsMoved,
          &m_breakpointSaveTimer, [this]() { m_breakpointSaveTimer.start(); });
  connect(&BreakpointManager::instance(),
          &BreakpointManager::dataBreakpointsChanged, this,
          [saveBreakpoints]() { saveBreakpoints(); });
  connect(&BreakpointManager::instance(),
          &BreakpointManager::functionBreakpointsChanged, this,
          [saveBreakpoints]() { saveBreakpoints(); });
  connect(&BreakpointManager::instance(),
          &BreakpointManager::exceptionBreakpointsChanged, this,
          [saveBreakpoints]() { saveBreakpoints(); });

  const auto saveWatches = []() {
    if (!WatchManager::instance().lightpadWatchesPath().isEmpty()) {
      WatchManager::instance().saveToLightpadDir();
    }
  };
  connect(&WatchManager::instance(), &WatchManager::watchAdded, this,
          [saveWatches](const WatchExpression &) { saveWatches(); });
  connect(&WatchManager::instance(), &WatchManager::watchRemoved, this,
          [saveWatches](int) { saveWatches(); });
  connect(&WatchManager::instance(), &WatchManager::allWatchesCleared, this,
          [saveWatches]() { saveWatches(); });

  connect(&ThemeEngine::instance(), &ThemeEngine::themeChanged, this,
          &MainWindow::applyActiveTheme);
  setupWorkspaceChrome();
  // A restored tab replaces this title.
  setWindowTitle("Lightpad");
  loadSettings();
  setupDocumentRecovery();
}

LightpadTabWidget *MainWindow::currentTabWidget() const {
  return m_splitEditorContainer ? m_splitEditorContainer->currentTabWidget()
                                : ui->tabWidget;
}

QList<LightpadTabWidget *> MainWindow::allTabWidgets() const {
  if (m_splitEditorContainer) {
    return m_splitEditorContainer->allTabWidgets();
  }
  return {ui->tabWidget};
}

void MainWindow::setRowCol(int row, int col) {
  ui->rowCol->setText("Ln " + QString::number(row) + ", Col " +
                      QString::number(col));
  ensureStatusLabels();
}

void MainWindow::connectVimMode(TextArea *textArea) {
  if (!textArea) {
    return;
  }
  VimMode *vimMode = textArea->vimMode();
  if (!vimMode) {
    return;
  }

  disconnectVimMode();
  ensureStatusLabels();
  m_connectedVimMode = vimMode;

  connect(
      vimMode, &VimMode::modeChanged, this, [this, textArea](VimEditMode mode) {
        if (!textArea || !textArea->isVimModeEnabled()) {
          updateVimStatusLabel("");
          hideVimCommandPanel();
          return;
        }
        if (mode == VimEditMode::Command) {
          VimMode *vim = textArea->vimMode();
          showVimCommandPanel(QString(vim->commandType()), vim->commandText());
        } else {
          hideVimCommandPanel();
        }
        updateVimStatusLabel(textArea->vimMode()->modeName());
      });

  connect(vimMode, &VimMode::statusMessage, this,
          [this](const QString &message) { showVimStatusMessage(message); });

  connect(vimMode, &VimMode::commandBufferChanged, this,
          [this, textArea](const QString &) {
            if (!textArea || !textArea->isVimModeEnabled()) {
              return;
            }
            VimMode *currentVim = textArea->vimMode();
            if (!currentVim || currentVim->mode() != VimEditMode::Command) {
              return;
            }
            showVimCommandPanel(QString(currentVim->commandType()),
                                currentVim->commandText());
            if (findReplacePanel)
              findReplacePanel->setSearchCursorPosition(
                  currentVim->commandCursorPosition());
          });

  connect(vimMode, &VimMode::commandExecuted, this,
          [this, textArea](const QString &command) {
            auto later = [this](std::function<void()> action) {
              QTimer::singleShot(0, this, std::move(action));
            };
            if (command == "save") {
              on_actionSave_triggered();
            } else if (command == "saveAll") {
              saveModifiedFiles(SaveScope::AllEditors);
            } else if (command == "saveAs") {
              on_actionSave_as_triggered();
            } else if (command == "quit") {
              later([this]() { closeCurrentTab(); });
            } else if (command == "closeWithoutSaving") {
              QPointer<TextArea> area(textArea);
              later([this, area]() {
                if (area)
                  area->removeIconUnsaved();
                closeCurrentTab();
              });
            } else if (command == "quitAll") {
              later([this]() { on_actionQuit_triggered(); });
            } else if (command == "forceQuit") {
              later([this]() {
                for (LightpadTabWidget *tabWidget : allTabWidgets()) {
                  for (int i = 0; tabWidget && i < tabWidget->count(); ++i) {
                    LightpadPage *page = tabWidget->getPage(i);
                    if (page && page->getTextArea())
                      page->getTextArea()->removeIconUnsaved();
                  }
                }
                on_actionQuit_triggered();
              });
            } else if (command == "newFile") {
              later([this]() { on_actionNew_File_triggered(); });
            } else if (command == "closeSplit") {
              later([this]() { on_actionClose_Editor_Group_triggered(); });
            } else if (command == "unsplitAll") {
              later([this]() { on_actionUnsplit_All_triggered(); });
            } else if (command == "focusNextSplit") {
              later([this]() { on_actionFocus_Next_Group_triggered(); });
            } else if (command == "focusPrevSplit") {
              later([this]() { on_actionFocus_Previous_Group_triggered(); });
            } else if (command == "goToDefinition") {
              goToDefinitionAtCursor();
            } else if (command == "fold") {
              on_actionFold_Current_triggered();
            } else if (command == "unfold") {
              on_actionUnfold_Current_triggered();
            } else if (command == "toggleFold") {
              if (TextArea *area = getCurrentTextArea())
                area->toggleFoldAtLine(area->textCursor().blockNumber());
            } else if (command == "foldAll") {
              on_actionFold_All_triggered();
            } else if (command == "unfoldAll") {
              on_actionUnfold_All_triggered();
            } else if (command == "vim:on") {
              if (!settings.vimModeEnabled) {
                on_actionToggle_Vim_Mode_triggered();
              }
            } else if (command == "vim:off") {
              if (settings.vimModeEnabled) {
                on_actionToggle_Vim_Mode_triggered();
              }
            } else if (command == "nextTab") {
              LightpadTabWidget *tabWidget = currentTabWidget();
              if (tabWidget && tabWidget->count() > 1) {
                tabWidget->setCurrentIndex((tabWidget->currentIndex() + 1) %
                                           (tabWidget->count() - 1));
              }
            } else if (command == "prevTab") {
              LightpadTabWidget *tabWidget = currentTabWidget();
              if (tabWidget && tabWidget->count() > 1) {
                int idx = tabWidget->currentIndex() - 1;
                if (idx < 0)
                  idx = tabWidget->count() - 2;
                tabWidget->setCurrentIndex(idx);
              }
            } else if (command == "splitHorizontal") {
              on_actionSplit_Horizontally_triggered();
            } else if (command == "splitVertical") {
              on_actionSplit_Vertically_triggered();
            } else {
              handleVimEditorCommand(textArea, command);
            }
          });

  connect(vimMode, &VimMode::pendingKeysChanged, this,
          [this, textArea](const QString &keys) {
            if (!textArea || !textArea->isVimModeEnabled())
              return;
            if (keys.isEmpty()) {
              if (vimStatusLabel)
                updateVimStatusLabel(textArea->vimMode()->modeName());
            } else {
              showVimStatusMessage(textArea->vimMode()->modeName() + "  " +
                                   keys);
            }
          });

  connect(vimMode, &VimMode::macroRecordingChanged, this,
          [this](bool recording, QChar reg) {
            if (recording) {
              showVimStatusMessage(QString("recording @%1").arg(reg));
            }
          });

  connect(vimMode, &VimMode::searchHighlightRequested, this,
          [textArea](const QString &pattern, bool enabled) {
            if (!textArea)
              return;
            if (enabled && !pattern.isEmpty()) {

              textArea->updateSyntaxHighlightTags(pattern);
            } else {

              textArea->updateSyntaxHighlightTags(QString());
            }
          });

  updateVimStatusLabel(textArea->isVimModeEnabled() ? vimMode->modeName() : "");
  if (!textArea->isVimModeEnabled()) {
    hideVimCommandPanel();
  }
}

void MainWindow::disconnectVimMode() {
  if (!m_connectedVimMode) {
    return;
  }
  m_connectedVimMode->disconnect(this);
  m_connectedVimMode = nullptr;
}

void MainWindow::showVimCommandPanel(const QString &prefix,
                                     const QString &buffer) {
  m_vimCommandPanelActive = true;
  if (findReplacePanel) {
    findReplacePanel->setVimCommandMode(true);
  }
  showFindReplace(true);
  if (!findReplacePanel) {
    return;
  }
  ensureStatusLabels();
  findReplacePanel->setReplaceVisibility(false);
  findReplacePanel->setVimCommandMode(true);
  findReplacePanel->setSearchPrefix(prefix);
  findReplacePanel->setSearchText(buffer);
  findReplacePanel->setFocusOnSearchBox();
}

void MainWindow::hideVimCommandPanel() {
  const bool wasActive =
      findReplacePanel && findReplacePanel->isVimCommandMode();
  if (wasActive) {
    findReplacePanel->setVimCommandMode(false);
    findReplacePanel->close();
  }
  m_vimCommandPanelActive = false;
  if (wasActive) {
    if (TextArea *textArea = getCurrentTextArea())
      textArea->setFocus();
  }
}

void MainWindow::setTabWidthLabel(QString text) { ui->tabWidth->setText(text); }

void MainWindow::setLanguageHighlightLabel(QString text) {
  ui->languageHighlight->setText(text);
}

MainWindow::~MainWindow() {
  qApp->removeEventFilter(this);
  // Programs still running in terminals are stopped while the child widgets
  // are destroyed; launches must not react to that with half the window gone.
  stopFollowingLaunches();
  m_globalSettingsLoaded = false;
  if (findReplacePanel)
    findReplacePanel->setMainWindow(nullptr);
  hide();
  delete m_documentRecovery;
  m_documentRecovery = nullptr;
  // These use the editors and the AI workspace, which go away below.
  delete preferences;
  delete aiDock;
  aiDock = nullptr;
  aiPanel = nullptr;
  delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event) {
  if (findReplacePanel && findReplacePanel->isBusy()) {
    event->ignore();
    statusBar()->showMessage(
        tr("Wait for the replacement batch to finish, or stop it in Search."),
        5000);
    return;
  }
  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    if (!tabWidget) {
      continue;
    }
    for (int i = 0; i < tabWidget->count(); ++i) {
      if (!maybeSaveTab(tabWidget, i)) {
        event->ignore();
        return;
      }
    }
  }

  if (!VimSession::closeAll(this)) {
    event->ignore();
    return;
  }

  // Whatever is still unsaved now is given up.
  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    for (int i = 0; tabWidget && i < tabWidget->count(); ++i) {
      LightpadPage *page = tabWidget->getPage(i);
      if (page && page->getTextArea() && page->getTextArea()->changesUnsaved())
        BreakpointManager::instance().restoreMovedLines(
            tabWidget->getFilePath(i));
    }
  }
  if (m_breakpointSaveTimer.isActive()) {
    m_breakpointSaveTimer.stop();
    if (!BreakpointManager::instance().lightpadBreakpointsPath().isEmpty())
      BreakpointManager::instance().saveToLightpadDir();
  }

  LOG_INFO("closeEvent: saving settings before close");
  saveSettings();

  if (preferences) {
    preferences->close();
  }

  QMainWindow::closeEvent(event);
  if (event->isAccepted() && m_documentRecovery) {
    QString error;
    if (!m_documentRecovery->finishSession(&error))
      LOG_WARNING("Recovery cleanup: " + error);
  }
}

QString MainWindow::textAreaSettingsPath() const {
  QString settingsDir = SettingsManager::instance().getSettingsDirectory();
  if (!settingsDir.isEmpty()) {
    QDir dir;
    dir.mkpath(settingsDir);
    return QDir(settingsDir).filePath("editor_settings.json");
  }

  QString fallbackDir = QDir::home().filePath(".lightpad");
  QDir dir;
  dir.mkpath(fallbackDir);
  return QDir(fallbackDir).filePath("editor_settings.json");
}

void MainWindow::loadSettings() {
  QString editorSettingsPath = textAreaSettingsPath();
  if (QFileInfo(editorSettingsPath).exists()) {
    settings.loadSettings(editorSettingsPath);
  } else if (QFileInfo("settings.json").exists()) {

    settings.loadSettings("settings.json");
    settings.saveSettings(editorSettingsPath);
    LOG_INFO(QString("Migrated editor settings to global path: %1")
                 .arg(editorSettingsPath));
  } else {
    // Without saving: no panel is open yet, and that would become the choice.
    settings.tabWidth = defaultTabWidth;
    updateAllTextAreas(&TextArea::setTabWidth, defaultTabWidth);
  }

  SettingsManager &globalSettings = SettingsManager::instance();
  globalSettings.loadSettings();
  const bool firstStart =
      !QFileInfo::exists(globalSettings.getSettingsFilePath());
  AiService::instance().loadSettings();
  m_restoringSession = true;
  setInlineBlameEnabled(
      globalSettings.getValue("inlineBlameEnabled", false).toBool());

  m_pinnedRunFilePath =
      globalSettings.getValue("pinnedRunTarget", QString()).toString();
  m_preferredCMakeTarget =
      globalSettings.getValue("preferredCMakeTarget", QString()).toString();
  m_preferredCMakeTargetRoot =
      globalSettings.getValue("preferredCMakeTargetRoot", QString()).toString();
  invalidateRunTargetCache();
  refreshLaunchButtons();

  if (autoSaveManager) {
    autoSaveManager->setEnabled(
        globalSettings.getValue("autoSaveFiles", true).toBool());
  }
  QString fontFamily =
      globalSettings.getValue("fontFamily", "Ubuntu Mono").toString();
  int fontSize = globalSettings.getValue("fontSize", defaultFontSize).toInt();
  int fontWeight = SettingsManager::normalizeFontWeight(
      globalSettings.getValue("fontWeight", static_cast<int>(QFont::Normal))
          .toInt());
  bool fontItalic = globalSettings.getValue("fontItalic", false).toBool();
  settings.mainFont = QFont(fontFamily, fontSize, fontWeight, fontItalic);

  updateAllTextAreas(&TextArea::loadSettings, settings);
  globalSettings.setValue("tabWidth", settings.tabWidth);
  const QJsonObject savedThemeObject =
      globalSettings.getSettingsObject().value("theme").toObject();
  if (!savedThemeObject.isEmpty()) {
    settings.theme.read(savedThemeObject);
  }
  ThemeDefinition savedThemeDefinition;
  bool hasSavedThemeDefinition = false;
  const QJsonObject savedThemeDefinitionObject =
      settingsObject(globalSettings, "activeThemeDefinition");
  if (!savedThemeDefinitionObject.isEmpty()) {
    savedThemeDefinition.read(savedThemeDefinitionObject);
    hasSavedThemeDefinition = !savedThemeDefinition.name.trimmed().isEmpty();
  }
  const QString savedThemeName =
      globalSettings.getValue("activeThemeName", QString()).toString();
  if (!savedThemeName.isEmpty() &&
      ThemeEngine::instance().hasTheme(savedThemeName)) {
    setTheme(ThemeEngine::instance().themeByName(savedThemeName));
  } else if (hasSavedThemeDefinition) {
    setTheme(savedThemeDefinition);
  } else if (firstStart) {
    setTheme(ThemeEngine::instance().activeThemeSource());
  } else {
    setTheme(settings.theme);
  }
  if (ui->actionToggle_Vim_Mode) {
    ui->actionToggle_Vim_Mode->setChecked(settings.vimModeEnabled);
  }

  m_explorerVisible = globalSettings.getValue("showExplorer", true).toBool();
  QString lastProject =
      globalSettings.getValue("lastProjectPath", "").toString();
  if (!lastProject.isEmpty() && QDir(lastProject).exists()) {
    const QString resolvedRoot = resolveProjectRootForPath(lastProject);
    setProjectRootPath(resolvedRoot.isEmpty() ? lastProject : resolvedRoot);
    QDir::setCurrent(m_projectRootPath);
  } else {
    // Restoring a project already initialized Git for its root.
    updateGitIntegrationForPath(QDir::currentPath());
  }

  loadTreeStateFromSettings(m_projectRootPath);

  const QJsonArray openTabs = settingsArray(globalSettings, "openTabs");
  const QJsonObject savedFilePositions =
      settingsObject(globalSettings, "currentFilePositions");
  LOG_INFO(
      QString("loadSettings: openTabs has %1 entries").arg(openTabs.size()));
  for (const QJsonValue &val : openTabs) {
    QJsonObject tabState;
    QString filePath;
    if (val.isObject()) {
      tabState = val.toObject();
      filePath = tabState.value(kSessionTabPathKey).toString();
    } else {
      filePath = val.toString();
      tabState = savedFilePositions.value(filePath).toObject();
    }
    LOG_INFO(QString("loadSettings: restoring tab '%1' exists=%2")
                 .arg(filePath)
                 .arg(QFileInfo(filePath).exists()));
    if (!filePath.isEmpty() && QFileInfo(filePath).exists()) {
      openFileAndAddToNewTab(filePath);
      if (TextArea *textArea = getCurrentTextArea()) {
        QTextCursor cursor = textArea->textCursor();
        cursor.setPosition(qBound(0,
                                  tabState.value(kSessionTabCursorKey).toInt(),
                                  textArea->document()->characterCount() - 1));
        textArea->setTextCursor(cursor);
        if (QScrollBar *scrollBar = textArea->verticalScrollBar()) {
          scrollBar->setValue(
              tabState.value(kSessionTabVerticalScrollKey).toInt());
        }
        if (QScrollBar *scrollBar = textArea->horizontalScrollBar()) {
          scrollBar->setValue(
              tabState.value(kSessionTabHorizontalScrollKey).toInt());
        }
      }
    }
  }

  applyTreeExpandedStateToViews();
  restoreSessionUiState();
  m_restoringSession = false;
  // Only the final active tab needs a diff and blame. Other tabs refresh
  // through setupTextArea when first selected.
  if (auto *tabs = currentTabWidget(); tabs && getCurrentTextArea()) {
    const QString path = tabs->getFilePath(tabs->currentIndex());
    if (!path.isEmpty())
      refreshEditorGitDetails(path);
  }
  m_globalSettingsLoaded = true;
}

void MainWindow::saveSettings() {
  LOG_DEBUG(QString("Saving settings, showLineNumberArea: %1")
                .arg(settings.showLineNumberArea));
  settings.saveSettings(textAreaSettingsPath());

  SettingsManager &globalSettings = SettingsManager::instance();
  globalSettings.setValue("lastProjectPath", m_projectRootPath);
  globalSettings.setValue("showSourceControlDock",
                          sourceControlDock && sourceControlDock->isVisible());
  globalSettings.setValue("showDebugDock", debugDock && debugDock->isVisible());
  globalSettings.setValue("showTerminalDock",
                          m_terminalDock && m_terminalDock->isVisible());
  globalSettings.setValue("showProblemsDock",
                          m_problemsDock && m_problemsDock->isVisible());
  globalSettings.setValue("showTestDock", testDock && testDock->isVisible());
  globalSettings.setValue("showDatabaseDock",
                          databaseDock && databaseDock->isVisible());
  globalSettings.setValue("showAiDock", aiDock && aiDock->isVisible());
  globalSettings.setValue("showMarkdownPreviewDock",
                          m_markdownPreviewDock &&
                              m_markdownPreviewDock->isVisible());
  globalSettings.setValue("showLatexPreviewDock",
                          m_latexPreviewDock &&
                              m_latexPreviewDock->isVisible());
  globalSettings.setValue(
      "markdownPreviewFilePath",
      m_markdownPreviewPanel ? m_markdownPreviewPanel->filePath() : QString());
  globalSettings.setValue(
      "latexPreviewFilePath",
      m_latexPreviewPanel ? m_latexPreviewPanel->sourcePath() : QString());
  globalSettings.setValue("showFindReplacePanel",
                          findReplacePanel && findReplacePanel->isVisible());
  globalSettings.setValue("findReplaceOnlyFind",
                          !findReplacePanel || findReplacePanel->isOnlyFind());
  globalSettings.setValue("findReplaceGlobalMode",
                          findReplacePanel && findReplacePanel->isVisible() &&
                              findReplacePanel->isGlobalMode());
  globalSettings.setValue("showPreferencesDialog",
                          preferences && preferences->isVisible());
  globalSettings.setValue(
      "showRunConfigurationDialog",
      hasVisibleChildWidget<LaunchConfigurationsDialog>(this));
  globalSettings.setValue("showFormatConfigurationDialog",
                          hasVisibleChildWidget<FormatTemplateSelector>(this));
  // Run and Debug share the configurations dialog.
  globalSettings.setValue("showDebugConfigurationDialog", false);
  globalSettings.setValue("showTestConfigurationDialog",
                          hasVisibleChildWidget<TestConfigurationDialog>(this));
  globalSettings.setValue("showShortcutsDialog",
                          hasVisibleChildWidget<ShortcutsDialog>(this));
  globalSettings.setValue("showCommandPalette",
                          commandPalette && commandPalette->isVisible());
  globalSettings.setValue("showGoToLineDialog",
                          goToLineDialog && goToLineDialog->isVisible());
  globalSettings.setValue("showGoToSymbolDialog",
                          goToSymbolDialog && goToSymbolDialog->isVisible());
  globalSettings.setValue("showFileQuickOpen",
                          fileQuickOpen && fileQuickOpen->isVisible());
  globalSettings.setValue("showRecentFilesDialog",
                          recentFilesDialog && recentFilesDialog->isVisible());
  // Not while the window is still growing to its full size.
  if (m_panelSizes.isEmpty()) {
    QJsonObject sizes = settingsObject(globalSettings, "panelSizes");
    const auto panels = frontPanels();
    for (auto it = panels.begin(); it != panels.end(); ++it)
      sizes[it.key()->objectName()] =
          DockUtils::areaSize(this, it.key(), it.value());
    globalSettings.setValue("panelSizes", sizes);
  }
  globalSettings.setValue(
      "mainWindowDockState",
      QString::fromLatin1(QMainWindow::saveState().toBase64()));

  QJsonArray openTabs;
  QJsonObject filePositions;
  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    for (int i = 0; i < tabWidget->count(); i++) {
      QString filePath = tabWidget->getFilePath(i);
      LOG_INFO(
          QString("saveSettings: tab %1 filePath='%2'").arg(i).arg(filePath));
      if (!filePath.isEmpty()) {
        QJsonObject tabState;
        tabState[kSessionTabPathKey] = filePath;
        if (LightpadPage *page = tabWidget->getPage(i)) {
          if (TextArea *textArea = page->getTextArea()) {
            tabState[kSessionTabCursorKey] = textArea->textCursor().position();
            if (QScrollBar *scrollBar = textArea->verticalScrollBar()) {
              tabState[kSessionTabVerticalScrollKey] = scrollBar->value();
            }
            if (QScrollBar *scrollBar = textArea->horizontalScrollBar()) {
              tabState[kSessionTabHorizontalScrollKey] = scrollBar->value();
            }
          }
        }
        openTabs.append(tabState);
        filePositions[filePath] = tabState;
      }
    }
  }
  LOG_INFO(QString("saveSettings: saving %1 open tabs").arg(openTabs.size()));
  globalSettings.setValue("openTabs", openTabs);
  globalSettings.setValue("currentFilePositions", filePositions);
  QJsonObject themeJson;
  settings.theme.write(themeJson);
  globalSettings.setValue("theme", themeJson);
  const ThemeEngine &themes = ThemeEngine::instance();
  QJsonObject activeThemeJson;
  if (!themes.isActiveThemeRegistered()) {
    themes.activeThemeSource().write(activeThemeJson);
  }
  globalSettings.setValue("activeThemeDefinition", activeThemeJson);
  globalSettings.setValue(
      "activeThemeName",
      activeThemeJson.isEmpty() ? themes.activeThemeSource().name : QString());
  LightpadTabWidget *tabWidget = currentTabWidget();
  const int currentIndex = tabWidget ? tabWidget->currentIndex() : -1;
  globalSettings.setValue("currentFilePath",
                          (tabWidget && currentIndex >= 0)
                              ? tabWidget->getFilePath(currentIndex)
                              : QString());
  if (testPanel) {
    testPanel->saveState();
  }
  if (databasePanel) {
    databasePanel->saveState();
  }
  persistTreeStateToSettings();
  globalSettings.saveSettings();
}

QHash<QDockWidget *, Qt::Orientation> MainWindow::frontPanels() const {
  QHash<QDockWidget *, Qt::Orientation> panels;
  for (auto *dock : findChildren<QDockWidget *>()) {
    if (!dock->isFloating() && DockUtils::isInFront(dock)) {
      const auto area = dockWidgetArea(dock);
      panels.insert(dock, area == Qt::BottomDockWidgetArea ||
                                  area == Qt::TopDockWidgetArea
                              ? Qt::Vertical
                              : Qt::Horizontal);
    }
  }
  return panels;
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
  if (!m_panelSizes.isEmpty())
    QTimer::singleShot(0, this, &MainWindow::restorePanelSizes);
}

void MainWindow::restorePanelSizes() {
  const auto panels = frontPanels();
  for (auto it = panels.begin(); it != panels.end(); ++it) {
    const int size = m_panelSizes.value(it.key()->objectName()).toInt();
    if (size > 0)
      resizeDocks({it.key()}, {size}, it.value());
  }
}

void MainWindow::restoreSessionUiState() {
  SettingsManager &globalSettings = SettingsManager::instance();
  const QString currentFilePath =
      globalSettings.getValue("currentFilePath", "").toString();
  const bool showSourceControlDock =
      globalSettings.getValue("showSourceControlDock", true).toBool();
  const bool showDebugDock =
      globalSettings.getValue("showDebugDock", false).toBool();
  const bool showTerminalDock =
      globalSettings.getValue("showTerminalDock", false).toBool();
  const bool showProblemsDock =
      globalSettings.getValue("showProblemsDock", false).toBool();
  const bool showTestDock =
      globalSettings.getValue("showTestDock", false).toBool();
  const bool showDatabaseDock =
      globalSettings.getValue("showDatabaseDock", false).toBool();
  const bool showAiDock = globalSettings.getValue("showAiDock", false).toBool();
  const QByteArray dockState = QByteArray::fromBase64(
      globalSettings.getValue("mainWindowDockState", "").toString().toLatin1());

  // Qt places a panel the saved layout does not know next to the others, not
  // among their tabs. Such a panel is created when it is first opened.
  const auto known = [&dockState](const char *dock) {
    QByteArray name;
    QDataStream stream(&name, QIODevice::WriteOnly);
    stream << QString::fromLatin1(dock);
    return dockState.contains(name);
  };
  if (known("terminalDock"))
    ensureTerminalWidget();
  if (known("problemsDock"))
    ensureProblemsPanel();
  if (known("sourceControlDock"))
    ensureSourceControlPanel();
  if (known("debugDock"))
    ensureDebugPanel();
  if (known("testDock"))
    ensureTestPanel();
  if (known("databaseDock"))
    ensureDatabasePanel();
  if (known("aiDock"))
    ensureAiPanel();

  const QString markdownPreviewFilePath =
      globalSettings.getValue("markdownPreviewFilePath", "").toString();
  if (globalSettings.getValue("showMarkdownPreviewDock", false).toBool() &&
      !markdownPreviewFilePath.isEmpty() &&
      QFileInfo(markdownPreviewFilePath).exists()) {
    openFileAndAddToNewTab(markdownPreviewFilePath);
    on_actionPreview_Markdown_triggered();
  }

  const QString latexPreviewFilePath =
      globalSettings.getValue("latexPreviewFilePath", "").toString();
  if (globalSettings.getValue("showLatexPreviewDock", false).toBool() &&
      !latexPreviewFilePath.isEmpty() &&
      QFileInfo(latexPreviewFilePath).exists()) {
    openFileAndAddToNewTab(latexPreviewFilePath);
    previewLatexDocument();
  }

  // The window is hidden, and gets its full size a little later. Until then,
  // Qt squeezes the layout to fit, so set the sizes again after each step.
  const bool restored =
      !dockState.isEmpty() && QMainWindow::restoreState(dockState);
  setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
  setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
  if (restored && testDock)
    testDock->setProperty("initialLayoutPending", false);
  polishDockTabBars();
  if (restored) {
    m_panelSizes = settingsObject(globalSettings, "panelSizes");
    // Qt puts the layout back for up to 150 ms after the last resize.
    QTimer::singleShot(300, this, &MainWindow::restorePanelSizes);
    QTimer::singleShot(1000, this, [this]() { m_panelSizes = {}; });
  }
  show();

  // The layout also says which panels are visible, and which tab is in front.
  const auto open = [&](const char *dock, bool wanted) {
    return wanted && !(restored && known(dock));
  };
  if (open("sourceControlDock", showSourceControlDock)) {
    ensureSourceControlPanel();
    revealRightDock(sourceControlDock, 340);
  }
  if (open("aiDock", showAiDock)) {
    ensureAiPanel();
    revealRightDock(aiDock, 420);
  }
  if (open("databaseDock", showDatabaseDock))
    showDatabasePanel();
  if (open("terminalDock", showTerminalDock))
    showTerminalPanel();
  if (open("problemsDock", showProblemsDock))
    showProblemsPanel();
  if (open("debugDock", showDebugDock)) {
    ensureDebugPanel();
    debugDock->show();
    debugDock->raise();
  }
  if (open("testDock", showTestDock)) {
    ensureTestPanel();
    testDock->show();
    testDock->raise();
  }
  if (ui->actionToggle_Merge_Conflicts) {
    ui->actionToggle_Merge_Conflicts->setChecked(
        conflictCenterDock && conflictCenterDock->isVisible());
  }
  if (ui->actionToggle_Terminal) {
    ui->actionToggle_Terminal->setChecked(m_terminalDock &&
                                          m_terminalDock->isVisible());
  }

  if (findReplacePanel && findReplacePanel->isVisible()) {
    findReplacePanel->hide();
  }
  if (globalSettings.getValue("showFindReplacePanel", false).toBool()) {
    const bool onlyFind =
        globalSettings.getValue("findReplaceOnlyFind", true).toBool();
    showFindReplace(onlyFind);
    if (findReplacePanel) {
      findReplacePanel->setGlobalMode(
          globalSettings.getValue("findReplaceGlobalMode", false).toBool());
      findReplacePanel->setReplaceVisibility(!onlyFind);
    }
  }

  if (globalSettings.getValue("showPreferencesDialog", false).toBool()) {
    on_actionPreferences_triggered();
  }
  if (globalSettings.getValue("showRunConfigurationDialog", false).toBool()) {
    openConfigurationDialog();
  }
  if (globalSettings.getValue("showFormatConfigurationDialog", false)
          .toBool()) {
    openFormatConfigurationDialog();
  }
  if (globalSettings.getValue("showDebugConfigurationDialog", false).toBool()) {
    openDebugConfigurationDialog();
  }
  if (globalSettings.getValue("showTestConfigurationDialog", false).toBool()) {
    openTestConfigurationDialog();
  }
  if (globalSettings.getValue("showShortcutsDialog", false).toBool()) {
    openShortcutsDialog();
  }
  if (globalSettings.getValue("showCommandPalette", false).toBool()) {
    showCommandPalette();
  }
  if (globalSettings.getValue("showGoToLineDialog", false).toBool()) {
    showGoToLineDialog();
  }
  if (globalSettings.getValue("showGoToSymbolDialog", false).toBool()) {
    showGoToSymbolDialog();
  }
  if (globalSettings.getValue("showFileQuickOpen", false).toBool()) {
    showFileQuickOpen();
  }
  if (globalSettings.getValue("showRecentFilesDialog", false).toBool()) {
    showRecentFilesDialog();
  }

  if (!currentFilePath.isEmpty() && QFileInfo(currentFilePath).exists()) {
    openFileAndAddToNewTab(currentFilePath);
  }
  syncViewToggleActionStates();
}

bool MainWindow::isCurrentMinimapVisible() const {
  LightpadTabWidget *tabWidget =
      const_cast<MainWindow *>(this)->currentTabWidget();
  if (!tabWidget) {
    return false;
  }

  LightpadPage *page = qobject_cast<LightpadPage *>(tabWidget->currentWidget());
  return page && page->isMinimapVisible();
}

void MainWindow::syncViewToggleActionStates() {
  ui->actionToggle_Explorer->setEnabled(!m_projectRootPath.isEmpty());
  ui->actionToggle_Explorer->setChecked(m_explorerVisible &&
                                        !m_projectRootPath.isEmpty());
  if (ui->actionToggle_Source_Control) {
    ui->actionToggle_Source_Control->setChecked(sourceControlDock &&
                                                sourceControlDock->isVisible());
  }
  if (ui->actionToggle_Terminal) {
    ui->actionToggle_Terminal->setChecked(m_terminalDock &&
                                          m_terminalDock->isVisible());
  }
  if (ui->actionToggle_Test_Panel) {
    ui->actionToggle_Test_Panel->setChecked(testDock && testDock->isVisible());
  }
  if (m_databaseToggleAction) {
    m_databaseToggleAction->setChecked(databaseDock &&
                                       databaseDock->isVisible());
  }
  if (m_aiToggleAction)
    m_aiToggleAction->setChecked(aiDock && aiDock->isVisible());
  if (ui->actionToggle_Problems) {
    ui->actionToggle_Problems->setChecked(m_problemsDock &&
                                          m_problemsDock->isVisible());
  }
  if (ui->actionToggle_Minimap) {
    ui->actionToggle_Minimap->setChecked(isCurrentMinimapVisible());
  }
}

void MainWindow::ensureProjectWorkspaceVisible() {
  if (m_projectRootPath.isEmpty()) {
    return;
  }

  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    if (!tabWidget) {
      continue;
    }

    bool hasPage = false;
    for (int i = 0; i < tabWidget->count(); i++) {
      if (tabWidget->getPage(i)) {
        hasPage = true;
        break;
      }
    }

    if (!hasPage) {
      tabWidget->addNewTab();
    }
  }
}

void MainWindow::applyLanguageOverride(const QString &languageId) {
  auto textArea = getCurrentTextArea();
  if (!textArea) {
    return;
  }

  LightpadTabWidget *tabWidget = currentTabWidget();
  QString filePath = tabWidget->getFilePath(tabWidget->currentIndex());

  QString canonicalLanguageId = LanguageCatalog::normalize(languageId);
  if (canonicalLanguageId.isEmpty()) {
    LOG_WARNING(
        QString("No canonical language ID found for: %1").arg(languageId));
    return;
  }

  if (!filePath.isEmpty()) {
    setHighlightOverrideForFile(filePath, canonicalLanguageId);
  }
  textArea->updateSyntaxHighlightTags("", canonicalLanguageId);
  textArea->setLanguage(canonicalLanguageId);
  highlightLanguage = canonicalLanguageId;
  QString displayName = LanguageCatalog::displayName(canonicalLanguageId);
  setLanguageHighlightLabel(displayName.isEmpty() ? canonicalLanguageId
                                                  : displayName);

  if (m_languageFeatureManager && !filePath.isEmpty()) {
    notifyDiagnosticsFileClosed(filePath);
    notifyDiagnosticsFileOpened(filePath);
  }
}

void MainWindow::applyHighlightForFile(const QString &filePath) {
  auto textArea = getCurrentTextArea();
  if (!textArea || filePath.isEmpty()) {
    return;
  }

  QString languageId = effectiveLanguageIdForFile(filePath);
  if (languageId.isEmpty()) {
    languageId = "plaintext";
  }

  QString extension = QFileInfo(filePath).completeSuffix().toLower();
  QString displayName = displayNameForLanguage(languageId, extension);
  if (!displayName.isEmpty()) {
    setLanguageHighlightLabel(displayName);
  }

  highlightLanguage = languageId;
  textArea->setLanguage(languageId);
  textArea->updateSyntaxHighlightTags("", languageId);

  if (!m_restoringSession) {
    refreshEditorGitDetails(filePath);
    m_gitStatusBarTimer.start();
  }
}

void MainWindow::refreshEditorGitDetails(const QString &filePath) {
  updateGitGutterForCurrentFile(filePath);
  showGitBlameForCurrentFile(isGitBlameEnabledForFile(filePath));
  updateInlineBlameForCurrentFile();
}

QString MainWindow::effectiveLanguageIdForFile(const QString &filePath) {
  QString overrideLanguageId = highlightOverrideForFile(filePath);
  if (!overrideLanguageId.isEmpty()) {
    QString canonicalOverride = LanguageCatalog::normalize(overrideLanguageId);
    if (!canonicalOverride.isEmpty()) {
      return canonicalOverride;
    }
  }

  QString detectedLanguageId =
      LanguageCatalog::normalize(detectLanguageIdForFile(filePath));
  if (!detectedLanguageId.isEmpty()) {
    return detectedLanguageId;
  }

  return "plaintext";
}

void MainWindow::showGitBlameForCurrentFile(bool enable) {
  TextArea *textArea = getCurrentTextArea();
  if (!textArea) {
    return;
  }

  QString filePath;
  QObject *parent = textArea;
  while (parent && filePath.isEmpty()) {
    if (auto *page = qobject_cast<LightpadPage *>(parent)) {
      filePath = page->getFilePath();
      break;
    }
    parent = parent->parent();
  }
  if (filePath.isEmpty()) {
    LightpadTabWidget *tabWidget = currentTabWidget();
    filePath = tabWidget ? tabWidget->getFilePath(tabWidget->currentIndex())
                         : QString();
  }
  if (!enable || !m_gitIntegration || filePath.isEmpty()) {
    textArea->clearGitBlameLines();
    return;
  }

  if (textArea->document()->isModified()) {
    textArea->markGitBlameOutdated();
    statusBar()->showMessage(
        tr("Save the file to refresh blame for the edited lines."), 5000);
    return;
  }

  QList<GitBlameLineInfo> blameLines = m_gitIntegration->getBlameInfo(filePath);
  if (blameLines.isEmpty()) {
    statusBar()->showMessage(tr("Git blame is unavailable for this file."),
                             5000);
  }
  QMap<int, QString> blameMap;
  QMap<int, GitBlameLineInfo> richBlameMap;
  for (const auto &info : blameLines) {
    QString label =
        QString("%1 \u2022 %2").arg(info.shortHash).arg(info.author);
    blameMap.insert(info.lineNumber, label);
    richBlameMap.insert(info.lineNumber, info);
  }
  textArea->setGitBlameLines(blameMap);
  textArea->setRichBlameData(richBlameMap);
  textArea->setGutterGitIntegration(m_gitIntegration);
}

bool MainWindow::isGitBlameEnabledForFile(const QString &filePath) const {
  return !filePath.isEmpty() && m_blameEnabledFiles.contains(filePath);
}

void MainWindow::setGitBlameEnabledForFile(const QString &filePath,
                                           bool enabled) {
  if (filePath.isEmpty()) {
    return;
  }

  if (enabled) {
    m_blameEnabledFiles.insert(filePath);
  } else {
    m_blameEnabledFiles.remove(filePath);
  }
}

void MainWindow::setInlineBlameEnabled(bool enabled) {
  m_inlineBlameEnabled = enabled;
  updateAllTextAreas(&TextArea::setInlineBlameEnabled, enabled);
  if (!enabled) {
    updateAllTextAreas(&TextArea::clearInlineBlameData);
  }
  updateInlineBlameForCurrentFile();

  auto &globalSettings = SettingsManager::instance();
  if (globalSettings.getValue("inlineBlameEnabled", false).toBool() !=
      enabled) {
    globalSettings.setValue("inlineBlameEnabled", enabled);
    globalSettings.saveSettings();
  }
}

bool MainWindow::isInlineBlameEnabled() const { return m_inlineBlameEnabled; }

void MainWindow::updateInlineBlameForCurrentFile() {
  TextArea *textArea = getCurrentTextArea();
  if (!textArea || !m_gitIntegration || !m_inlineBlameEnabled) {
    if (textArea) {
      textArea->setInlineBlameEnabled(false);
      textArea->clearInlineBlameData();
    }
    return;
  }

  QString filePath;
  LightpadTabWidget *tabWidget = currentTabWidget();
  if (tabWidget) {
    filePath = tabWidget->getFilePath(tabWidget->currentIndex());
  }

  if (filePath.isEmpty() || !m_gitIntegration->isValidRepository() ||
      textArea->document()->isModified()) {
    textArea->clearInlineBlameData();
    return;
  }

  QList<GitBlameLineInfo> blameLines = m_gitIntegration->getBlameInfo(filePath);
  QMap<int, QString> inlineData;
  for (const auto &info : blameLines) {
    const bool uncommitted =
        info.shortHash.isEmpty() ||
        info.shortHash.count(QLatin1Char('0')) == info.shortHash.size();
    QString text = uncommitted ? tr("You \u2022 Uncommitted changes")
                               : QString("%1, %2 \u2022 %3")
                                     .arg(info.author)
                                     .arg(info.relativeDate)
                                     .arg(info.summary);
    inlineData.insert(info.lineNumber, text);
  }
  textArea->setInlineBlameEnabled(true);
  textArea->setInlineBlameData(inlineData);
}

void MainWindow::updateGitGutterForCurrentFile(const QString &path) {
  TextArea *textArea = getCurrentTextArea();
  LightpadTabWidget *tabWidget = currentTabWidget();
  if (!textArea || (path.isEmpty() && !tabWidget)) {
    return;
  }

  const QString filePath =
      path.isEmpty() ? tabWidget->getFilePath(tabWidget->currentIndex()) : path;
  if (!m_gitIntegration || filePath.isEmpty()) {
    textArea->clearGitDiffLines();
    return;
  }

  const QList<GitDiffLineInfo> diffLines =
      m_gitIntegration->getDiffLines(filePath);
  QList<QPair<int, int>> gutterLines;
  gutterLines.reserve(diffLines.size());
  for (const auto &info : diffLines) {
    int type = 1;
    if (info.type == GitDiffLineInfo::Type::Added) {
      type = 0;
    } else if (info.type == GitDiffLineInfo::Type::Deleted) {
      type = 2;
    }
    gutterLines.append(qMakePair(info.lineNumber, type));
  }
  textArea->setGitDiffLines(gutterLines);
}

void MainWindow::updateGitStatusBar() {
  m_gitStatusBarTimer.stop();
  if (!m_gitIntegration) {
    return;
  }

  const auto syncVisibility = [this]() {
    for (QLabel *label : {m_gitBranchLabel, m_gitSyncLabel, m_gitDirtyLabel}) {
      label->setVisible(!label->text().isEmpty());
    }
  };

  if (!m_gitIntegration->isValidRepository()) {
    m_gitBranchLabel->clear();
    m_gitSyncLabel->clear();
    m_gitDirtyLabel->clear();
    syncVisibility();
    return;
  }

  QString branch = m_gitIntegration->currentBranch();
  m_gitBranchLabel->setText(branch.isEmpty() ? QStringLiteral("HEAD") : branch);

  int ahead = 0, behind = 0;
  if (m_gitIntegration->getAheadBehind(ahead, behind)) {
    QString syncText;
    if (ahead > 0)
      syncText += QString("\u2191%1").arg(ahead);
    if (behind > 0) {
      if (!syncText.isEmpty())
        syncText += " ";
      syncText += QString("\u2193%1").arg(behind);
    }
    if (syncText.isEmpty())
      syncText = "\u2713";
    m_gitSyncLabel->setText(syncText);
    m_gitSyncLabel->setToolTip(
        QString("Ahead: %1, Behind: %2").arg(ahead).arg(behind));
  } else {
    m_gitSyncLabel->clear();
  }

  bool dirty = m_gitIntegration->isDirty();
  m_gitDirtyLabel->setText(dirty ? "\u25CF" : "");
  m_gitDirtyLabel->setToolTip(dirty ? tr("Uncommitted changes")
                                    : tr("Working tree clean"));
  syncVisibility();
}

QString
MainWindow::detectLanguageIdForExtension(const QString &extension) const {
  return LanguageCatalog::languageForExtension(extension);
}

QString MainWindow::detectLanguageIdForFile(const QString &filePath) const {
  const QFileInfo info(filePath);
  const QString fileName = info.fileName();
  const QString fileNameLower = fileName.toLower();
  if (fileNameLower == "dockerfile" || fileNameLower == "containerfile") {
    return "dockerfile";
  }
  if (fileNameLower == "makefile" || fileNameLower == "gnumakefile") {
    return "make";
  }
  if (fileName == "BUILD" || fileName == "WORKSPACE" ||
      fileNameLower == "build.bazel" || fileNameLower == "workspace.bazel" ||
      fileNameLower == "module.bazel") {
    return "bazel";
  }
  if (fileNameLower == "meson.build" || fileNameLower == "meson_options.txt") {
    return "meson";
  }
  if (fileNameLower == "build.ninja") {
    return "ninja";
  }
  if (fileNameLower == "cmakelists.txt") {
    return "cmake";
  }
  return detectLanguageIdForExtension(info.completeSuffix().toLower());
}

QString MainWindow::displayNameForLanguage(const QString &languageId,
                                           const QString &extension) const {
  Q_UNUSED(extension);
  QString displayName = LanguageCatalog::displayName(languageId);
  if (!displayName.isEmpty()) {
    return displayName;
  }
  return languageId;
}

void MainWindow::loadHighlightOverridesForDir(const QString &dirPath) {
  if (dirPath.isEmpty()) {
    return;
  }

  QString configDir = dirPath + "/.lightpad";
  QString configFile = configDir + "/highlight_config.json";
  if (m_loadedHighlightOverrideDirs.contains(configDir)) {
    return;
  }

  if (!QFileInfo(configFile).exists()) {
    m_loadedHighlightOverrideDirs.insert(configDir);
    return;
  }

  QFile file(configFile);
  if (!file.open(QIODevice::ReadOnly)) {
    LOG_WARNING(QString("Failed to open highlight config: %1").arg(configFile));
    return;
  }

  QByteArray data = file.readAll();
  file.close();

  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    LOG_WARNING(QString("Failed to parse highlight config: %1")
                    .arg(parseError.errorString()));
    return;
  }

  QJsonObject root = doc.object();
  QJsonArray assignments = root.value("assignments").toArray();
  for (const QJsonValue &value : assignments) {
    QJsonObject obj = value.toObject();
    QString fileName = obj.value("file").toString();
    QString languageId =
        LanguageCatalog::normalize(obj.value("language").toString());
    if (fileName.isEmpty() || languageId.isEmpty()) {
      continue;
    }
    QString absolutePath = dirPath + "/" + fileName;
    m_highlightOverrides[absolutePath] = languageId;
  }

  m_loadedHighlightOverrideDirs.insert(configDir);
  LOG_INFO(QString("Loaded %1 highlight overrides from %2")
               .arg(assignments.size())
               .arg(configFile));
}

bool MainWindow::saveHighlightOverridesForDir(const QString &dirPath) const {
  if (dirPath.isEmpty()) {
    return false;
  }

  QString configDir = dirPath + "/.lightpad";
  QString configFile = configDir + "/highlight_config.json";

  QJsonArray assignments;
  for (auto it = m_highlightOverrides.begin(); it != m_highlightOverrides.end();
       ++it) {
    QFileInfo fileInfo(it.key());
    if (fileInfo.absoluteDir().path() == dirPath) {
      QJsonObject obj;
      obj["file"] = fileInfo.fileName();
      obj["language"] = it.value();
      assignments.append(obj);
    }
  }

  QDir dir;
  if (!dir.exists(configDir)) {
    if (!dir.mkpath(configDir)) {
      LOG_ERROR(
          QString("Failed to create config directory: %1").arg(configDir));
      return false;
    }
  }

  QJsonObject root;
  root["version"] = "1.0";
  root["assignments"] = assignments;

  QFile file(configFile);
  if (!file.open(QIODevice::WriteOnly)) {
    LOG_ERROR(QString("Failed to write highlight config: %1").arg(configFile));
    return false;
  }

  QJsonDocument doc(root);
  file.write(doc.toJson(QJsonDocument::Indented));
  file.close();

  LOG_INFO(QString("Saved %1 highlight overrides to %2")
               .arg(assignments.size())
               .arg(configFile));
  return true;
}

QString MainWindow::highlightOverrideForFile(const QString &filePath) {
  QFileInfo fileInfo(filePath);
  if (!fileInfo.exists()) {
    return QString();
  }

  loadHighlightOverridesForDir(fileInfo.absoluteDir().path());
  auto it = m_highlightOverrides.find(filePath);
  if (it != m_highlightOverrides.end()) {
    return it.value();
  }
  return QString();
}

void MainWindow::setHighlightOverrideForFile(const QString &filePath,
                                             const QString &languageId) {
  QFileInfo fileInfo(filePath);
  if (!fileInfo.exists()) {
    return;
  }

  QString canonicalLanguageId = LanguageCatalog::normalize(languageId);
  if (canonicalLanguageId.isEmpty()) {
    m_highlightOverrides.remove(filePath);
  } else {
    m_highlightOverrides[filePath] = canonicalLanguageId;
  }
  saveHighlightOverridesForDir(fileInfo.absoluteDir().path());
}

void MainWindow::ensureProjectSettings(const QString &path) {
  if (path.isEmpty()) {
    return;
  }

  QFileInfo rootInfo(path);
  if (!rootInfo.exists() || !rootInfo.isDir()) {
    LOG_WARNING(
        QString("Skipping project settings initialization for invalid path: %1")
            .arg(path));
    return;
  }

  QDir rootDir(path);
  QFileInfo configInfo(rootDir.filePath(".lightpad"));
  if (configInfo.exists() && !configInfo.isDir()) {
    LOG_ERROR(QString(".lightpad exists but is not a directory: %1")
                  .arg(configInfo.absoluteFilePath()));
    return;
  }

  if (!rootDir.exists(".lightpad")) {
    if (!rootDir.mkpath(".lightpad")) {
      LOG_ERROR(QString("Failed to create project config directory: %1")
                    .arg(path + "/.lightpad"));
      return;
    }
  }

  QString configDir = rootDir.filePath(".lightpad");

  QString highlightConfigPath = configDir + "/highlight_config.json";
  if (!QFileInfo(highlightConfigPath).exists()) {
    saveHighlightOverridesForDir(path);
  }

  DebugSettings::instance().initialize(path);
}

QString MainWindow::resolveProjectRootForPath(const QString &path) const {
  if (path.isEmpty()) {
    return QString();
  }

  QFileInfo pathInfo(path);
  QString startDirPath;
  if (pathInfo.exists() && pathInfo.isDir()) {
    startDirPath = pathInfo.absoluteFilePath();
  } else if (pathInfo.exists()) {
    startDirPath = pathInfo.absolutePath();
  } else {
    QFileInfo absoluteInfo(QDir::current().absoluteFilePath(path));
    startDirPath = absoluteInfo.isDir() ? absoluteInfo.absoluteFilePath()
                                        : absoluteInfo.absolutePath();
  }

  if (startDirPath.isEmpty()) {
    return QString();
  }

  const QString homePath = QDir::cleanPath(QDir::homePath());

  QDir dir(startDirPath);
  QString outermostLightpadRoot;
  QString innermostBuildRoot;

  while (dir.exists()) {
    const QString current = QDir::cleanPath(dir.absolutePath());

    const bool atHome = current == homePath;

    QFileInfo gitInfo(dir.filePath(".git"));
    if (gitInfo.exists() && !atHome) {
      return current;
    }

    if (innermostBuildRoot.isEmpty() && !atHome &&
        QFileInfo::exists(dir.filePath("CMakeLists.txt"))) {
      innermostBuildRoot = current;
    }

    QFileInfo lightpadInfo(dir.filePath(".lightpad"));
    if (lightpadInfo.exists() && lightpadInfo.isDir() && !atHome) {
      outermostLightpadRoot = current;
    }

    if (atHome || !dir.cdUp()) {
      break;
    }
  }

  if (!outermostLightpadRoot.isEmpty()) {
    return outermostLightpadRoot;
  }

  if (!innermostBuildRoot.isEmpty()) {
    return innermostBuildRoot;
  }

  return QDir::cleanPath(startDirPath);
}

bool MainWindow::isPathWithinRoot(const QString &path,
                                  const QString &rootPath) const {
  if (path.isEmpty() || rootPath.isEmpty()) {
    return false;
  }

  QFileInfo pathInfo(path);
  QString normalizedPath =
      pathInfo.isDir() ? pathInfo.absoluteFilePath() : pathInfo.absolutePath();
  normalizedPath = QDir::cleanPath(normalizedPath);
  const QString normalizedRoot = QDir::cleanPath(rootPath);

  if (normalizedPath == normalizedRoot) {
    return true;
  }

#ifdef Q_OS_WIN
  return normalizedPath.startsWith(normalizedRoot + "/") ||
         normalizedPath.startsWith(normalizedRoot + "\\");
#else
  return normalizedPath.startsWith(normalizedRoot + "/");
#endif
}

void MainWindow::ensureProjectRootForPath(const QString &path) {
  const QString resolvedRoot = resolveProjectRootForPath(path);
  if (resolvedRoot.isEmpty()) {
    return;
  }

  const QString normalizedCurrent = QDir::cleanPath(m_projectRootPath);
  const QString normalizedResolved = QDir::cleanPath(resolvedRoot);
  if (normalizedCurrent == normalizedResolved) {
    return;
  }

  if (normalizedCurrent.isEmpty()) {
    setProjectRootPath(normalizedResolved);
    return;
  }

  if (isPathWithinRoot(path, normalizedCurrent)) {
    return;
  }

  QFileInfo gitInfo(normalizedResolved + "/.git");
  if (gitInfo.exists() &&
      isPathWithinRoot(normalizedCurrent, normalizedResolved)) {
    setProjectRootPath(normalizedResolved);
    return;
  }
}

void MainWindow::updateAllTextAreas(void (TextArea::*f)(const Theme &),
                                    const Theme &theme) {
  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    auto textAreas = tabWidget->findChildren<TextArea *>();
    for (auto &textArea : textAreas)
      (textArea->*f)(theme);
  }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
  if (watched == problemsStatusLabel &&
      event->type() == QEvent::MouseButtonPress) {
    on_actionToggle_Problems_triggered();
    return true;
  }

  if (event->type() == QEvent::ReadOnlyChange && m_completionEngine &&
      watched == getCurrentTextArea())
    refreshEditorActions();

  const bool isVisibilityEvent = event->type() == QEvent::Show ||
                                 event->type() == QEvent::Hide ||
                                 event->type() == QEvent::Close;
  if (!isVisibilityEvent || !m_globalSettingsLoaded || m_restoringSession)
    return QMainWindow::eventFilter(watched, event);

  const bool isTrackedSessionWidget =
      watched == preferences || watched == findReplacePanel ||
      watched == commandPalette || watched == goToLineDialog ||
      watched == goToSymbolDialog || watched == fileQuickOpen ||
      watched == recentFilesDialog ||
      qobject_cast<LaunchConfigurationsDialog *>(watched) ||
      qobject_cast<FormatTemplateSelector *>(watched) ||
      qobject_cast<ShortcutsDialog *>(watched);
  if (isTrackedSessionWidget)
    saveSettings();

  return QMainWindow::eventFilter(watched, event);
}

void MainWindow::keyPressEvent(QKeyEvent *keyEvent) {

  if (keyEvent->matches(QKeySequence::Undo))
    undo();

  else if (keyEvent->matches(QKeySequence::Redo))
    redo();

  else if (keyEvent->matches(QKeySequence::ZoomIn))
    on_actionIncrease_Font_Size_triggered();

  else if (keyEvent->matches(QKeySequence::ZoomOut))
    on_actionDecrease_Font_Size_triggered();

  else if (keyEvent->matches(QKeySequence::Save))
    on_actionSave_triggered();

  else if (keyEvent->matches(QKeySequence::SaveAs))
    on_actionSave_as_triggered();

  else if (keyEvent->matches(QKeySequence::Find))
    showFindReplace();

  else if (keyEvent->matches(QKeySequence::Replace))
    showFindReplace(false);

  else if (keyEvent->key() == Qt::Key_F3 && findReplacePanel &&
           !findReplacePanel->isVimCommandMode()) {
    if (keyEvent->modifiers().testFlag(Qt::ShiftModifier))
      findReplacePanel->findPrevious();
    else
      findReplacePanel->findNext();
  }

  else if (keyEvent->key() == Qt::Key_Escape && m_vimCommandPanelActive) {
    hideVimCommandPanel();
  }

  else if (keyEvent->matches(QKeySequence::Close))
    closeCurrentTab();

  else if (keyEvent->matches(QKeySequence::AddTab))
    currentTabWidget()->addNewTab();

  else if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
           keyEvent->key() == Qt::Key_P) {
    showCommandPalette();
  }

  else if (keyEvent->modifiers() == Qt::ControlModifier &&
           keyEvent->key() == Qt::Key_G) {
    showGoToLineDialog();
  }

  else if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
           keyEvent->key() == Qt::Key_O) {
    showGoToSymbolDialog();
  }

  else if (keyEvent->modifiers() == Qt::ControlModifier &&
           keyEvent->key() == Qt::Key_P) {
    showFileQuickOpen();
  }

  else if (keyEvent->modifiers() == Qt::ControlModifier &&
           keyEvent->key() == Qt::Key_E) {
    showRecentFilesDialog();
  }

  else if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
           keyEvent->key() == Qt::Key_W) {
    toggleShowWhitespace();
  }

  else if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
           keyEvent->key() == Qt::Key_I) {
    toggleShowIndentGuides();
  }

  else if (keyEvent->key() == Qt::Key_F12 &&
           keyEvent->modifiers() == Qt::NoModifier) {
    goToDefinitionAtCursor();
  }

  else if (keyEvent->key() == Qt::Key_F2 &&
           keyEvent->modifiers() == Qt::NoModifier) {
    renameSymbolAtCursor();
  }

  else if (keyEvent->modifiers() == Qt::ControlModifier &&
           keyEvent->key() == Qt::Key_B) {
    goToDefinitionAtCursor();
  }

  else if (keyEvent->key() == Qt::Key_F11 &&
           keyEvent->modifiers() == Qt::NoModifier) {
    // Not a shortcut of the action: while debugging, F11 steps into a call. It
    // also comes here when the program is still on its way to the next line.
    if (!DebugSessionManager::instance().hasActiveSessions())
      on_actionToggle_Full_Screen_triggered();
  }

  else if (keyEvent->modifiers() == Qt::ControlModifier &&
           keyEvent->key() >= Qt::Key_1 && keyEvent->key() <= Qt::Key_9) {
    // The last tab is the button that adds one.
    LightpadTabWidget *tabs = currentTabWidget();
    const int index = keyEvent->key() - Qt::Key_1;
    if (index < tabs->count() - 1)
      tabs->setCurrentIndex(index);
  }

  else if (keyEvent->modifiers() == Qt::AltModifier &&
           keyEvent->key() == Qt::Key_Left) {
    navigateBack();
  }

  else if (keyEvent->modifiers() == Qt::AltModifier &&
           keyEvent->key() == Qt::Key_Right) {
    navigateForward();
  }
}

int MainWindow::getTabWidth() { return settings.tabWidth; }

int MainWindow::getFontSize() { return settings.mainFont.pointSize(); }

void MainWindow::openFileAndAddToNewTab(QString filePath, bool reuseAnyGroup) {
  LightpadTabWidget *tabWidget = currentTabWidget();

  QFileInfo fileInfo(filePath);
  if (!tabWidget || filePath.isEmpty() || !fileInfo.isFile())
    return;
  // Selecting a project root may change the process working directory.
  filePath = fileInfo.absoluteFilePath();
  if (!m_restoringSession && !m_followingHistory)
    recordNavigationLocation();

  QFile sqliteFile(filePath);
  if (sqliteFile.open(QIODevice::ReadOnly)) {
    const QByteArray header = sqliteFile.read(16);
    const QString suffix = fileInfo.suffix().toLower();
    if (header == QByteArray("SQLite format 3\0", 16) ||
        (fileInfo.size() == 0 &&
         QStringList{"db", "sqlite", "sqlite3", "db3", "s3db"}.contains(
             suffix))) {
      showDatabasePanel();
      databasePanel->openSqliteFile(fileInfo.absoluteFilePath());
      return;
    }
  }

  if (!m_restoringSession) {
    ensureProjectRootForPath(filePath);
  }

  if (m_projectRootPath.isEmpty()) {
    updateGitIntegrationForPath(filePath);
  }

  const QList<LightpadTabWidget *> searchedGroups =
      reuseAnyGroup ? allTabWidgets() : QList<LightpadTabWidget *>{tabWidget};
  const QString cleanFilePath = QDir::cleanPath(filePath);
  bool closedConflictedTab = false;
  for (LightpadTabWidget *group : searchedGroups) {
    if (!group || closedConflictedTab) {
      continue;
    }
    for (int i = 0; i < group->count(); i++) {
      const QString tabFilePath = group->getFilePath(i);
      if (tabFilePath.isEmpty() ||
          QDir::cleanPath(tabFilePath) != cleanFilePath) {
        continue;
      }

      if (!group->isViewerTab(i) && isConflictedPath(filePath)) {
        LightpadPage *openPage = group->getPage(i);
        TextArea *openArea = openPage ? openPage->getTextArea() : nullptr;
        if (!openArea || !openArea->changesUnsaved()) {
          group->forceCloseTab(i);
          closedConflictedTab = true;
          break;
        }
      }

      if (m_splitEditorContainer) {
        m_splitEditorContainer->setCurrentTabWidget(group);
      }
      group->setCurrentIndex(i);
      return;
    }
  }

  QString extension = fileInfo.suffix().toLower();

  if (ImageViewer::isSupportedImageFormat(extension)) {
    ImageViewer *imageViewer = new ImageViewer(this);
    if (imageViewer->loadImage(filePath)) {
      tabWidget->addViewerTab(imageViewer, filePath, m_projectRootPath);
    } else {
      delete imageViewer;
    }
    return;
  }

  if (openConflictResolver(filePath)) {
    return;
  }

#ifdef HAVE_PDF_SUPPORT

  if (PdfViewer::isSupportedPdfFormat(extension)) {
    PdfViewer *pdfViewer = new PdfViewer(this);
    if (pdfViewer->loadPdf(filePath)) {
      tabWidget->addViewerTab(pdfViewer, filePath, m_projectRootPath);
    } else {
      delete pdfViewer;
    }
    return;
  }
#endif

  const FileOpenChoice choice = confirmLargeOrBinaryOpen(filePath);
  if (choice == FileOpenChoice::Cancel ||
      openCsvViewer(tabWidget, filePath, choice))
    return;

  // Read before changing the tab. A file can disappear even while the user
  // is deciding whether to preview it.
  const bool preview = choice == FileOpenChoice::Preview;
  const auto file = FileOpenGuard::readFileCapped(
      filePath, preview ? FileOpenGuard::PreviewBytes : 0);
  if (!file) {
    ThemedMessageBox::critical(this, tr("Open File"),
                               tr("Cannot read %1.").arg(fileInfo.fileName()));
    return;
  }

  // Refresh older panes before recording the new disk version. Otherwise
  // opening a second pane could make an outdated draft eligible for autosave.
  if (checkExternalModification(filePath) && !reloadOpenFileFromDisk(filePath))
    return;

  auto *page = tabWidget->getCurrentPage();
  if (!page || !page->isEmptyUntitledEditor())
    tabWidget->addNewTab();
  TextArea *area = getCurrentTextArea();
  if (!area)
    return;

  if (preview) {
    area->setFilePreview(file->bytes, file->truncated);
  } else {
    FileOpenGuard::TextFormat format;
    area->setPlainText(FileOpenGuard::decodeText(file->bytes, &format));
    m_fileFormats.insert(cleanFilePath, format);
    if (format.encoding == FileOpenGuard::TextEncoding::Latin1) {
      statusBar()->showMessage(
          tr("%1 is not valid UTF-8, so it was opened as Latin-1 and will be "
             "saved the same way.")
              .arg(fileInfo.fileName()),
          8000);
    }
  }
  area->moveCursor(QTextCursor::Start);
  area->centerCursor();
  const int index = tabWidget->currentIndex();
  tabWidget->setFilePath(index, filePath);
  tabWidget->setTabText(index, fileInfo.fileName());
  recordFileState(filePath, *file);
  if (!preview && (!m_documentVersions.contains(filePath) ||
                   (m_languageFeatureManager &&
                    m_languageFeatureManager->isExternalDocument(filePath))))
    notifyDiagnosticsFileOpened(filePath);
  if (recentFilesManager)
    recentFilesManager->addFile(filePath);

  updateTabWidgetContext(tabWidget, index);
  if (!m_restoringSession)
    saveSettings();
}

bool MainWindow::openCsvViewer(LightpadTabWidget *tabWidget,
                               const QString &filePath, FileOpenChoice choice) {
  if (m_openCsvAsText ||
      !CsvViewer::isSupportedCsvFormat(QFileInfo(filePath).suffix())) {
    return false;
  }
  const bool preview = choice == FileOpenChoice::Preview;
  if (preview && FileOpenGuard::assess(filePath).looksBinary) {
    return false;
  }

  auto *viewer = new CsvViewer(this);
  if (!viewer->loadFile(filePath, preview ? FileOpenGuard::PreviewBytes : 0)) {
    ThemedMessageBox::warning(
        this, tr("CSV Viewer"),
        tr("Cannot open file: %1").arg(viewer->lastError()));
    delete viewer;
    return true;
  }
  // The viewer is read-only; "Edit as text" is the way back to the editor.
  // Defer it so the viewer is not destroyed inside its own button handler.
  connect(viewer, &CsvViewer::editAsTextRequested, this,
          [this](const QString &path) {
            QMetaObject::invokeMethod(
                this, [this, path]() { openCsvAsText(path); },
                Qt::QueuedConnection);
          });
  tabWidget->addViewerTab(viewer, filePath, m_projectRootPath);
  return true;
}

void MainWindow::openCsvAsText(const QString &filePath) {
  // Only the tables: an editor on the same file may hold unsaved edits.
  for (LightpadTabWidget *tabs : allTabWidgets()) {
    for (int i = tabs->count() - 1; i >= 0; --i) {
      if (tabs->isViewerTab(i) &&
          QDir::cleanPath(tabs->getFilePath(i)) == QDir::cleanPath(filePath)) {
        tabs->forceCloseTab(i);
      }
    }
  }
  m_openCsvAsText = true;
  openFileAndAddToNewTab(filePath);
  m_openCsvAsText = false;
}

void MainWindow::closeTabPage(QString filePath) {
  const QString removedPath = QDir::cleanPath(filePath);

  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    for (int i = tabWidget->count() - 1; i >= 0; --i) {
      const QString tabPath = tabWidget->getFilePath(i);
      if (tabPath.isEmpty()) {
        continue;
      }
      const QString cleanTabPath = QDir::cleanPath(tabPath);
      if (cleanTabPath == removedPath ||
          cleanTabPath.startsWith(removedPath + QLatin1Char('/'))) {
        tabWidget->forceCloseTab(i);
      }
    }
  }
  if (!m_restoringSession) {
    saveSettings();
  }
}

void MainWindow::retargetOpenPaths(const QString &oldPath,
                                   const QString &newPath) {
  const QString oldClean = QDir::cleanPath(oldPath);
  const QString newClean = QDir::cleanPath(newPath);
  bool changed = false;
  const auto retarget = [&](const QString &path) {
    const QString clean = QDir::cleanPath(path);
    return clean == oldClean || clean.startsWith(oldClean + '/')
               ? newClean + clean.mid(oldClean.size())
               : path;
  };
  QSet<QString> expanded;
  for (const QString &path : m_treeExpandedPaths)
    expanded.insert(retarget(path));
  m_treeExpandedPaths = expanded;
  if (!m_treeCurrentPath.isEmpty())
    m_treeCurrentPath = retarget(m_treeCurrentPath);
  if (!m_treeSearchOptions.scopePath.isEmpty()) {
    auto options = m_treeSearchOptions;
    options.scopePath = retarget(options.scopePath);
    if (!isPathWithinRoot(options.scopePath, m_projectRootPath))
      options.scopePath.clear();
    setTreeSearchOptions(options);
  }
  if (navigationHistory)
    navigationHistory->retargetPaths(oldPath, newPath);
  if (recentFilesManager)
    recentFilesManager->retargetPaths(oldPath, newPath);
  BreakpointManager::instance().retargetPaths(oldPath, newPath);

  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    for (int i = 0; i < tabWidget->count(); ++i) {
      const QString tabPath = tabWidget->getFilePath(i);
      if (tabPath.isEmpty()) {
        continue;
      }
      const QString retargeted = retarget(tabPath);
      if (retargeted == tabPath)
        continue;

      const QString cleanTabPath = QDir::cleanPath(tabPath);
      tabWidget->setFilePath(i, retargeted);
      tabWidget->setTabText(i, QFileInfo(retargeted).fileName());
      if (m_fileFormats.contains(cleanTabPath)) {
        // Encoding and line endings belong to the file, not to its old name.
        m_fileFormats.insert(retargeted, m_fileFormats.value(cleanTabPath));
      }
      if (m_fileStamps.contains(cleanTabPath))
        m_fileStamps.insert(retargeted, m_fileStamps.value(cleanTabPath));
      unwatchOpenFileIfUnused(tabPath);
      if (auto *page = tabWidget->getPage(i); page && page->getTextArea()) {
        watchOpenFile(retargeted);
        trackRecoveryEditor(page->getTextArea());
        updateAutoSave(retargeted);
        if (!page->getTextArea()->isFilePreview() &&
            !m_documentVersions.contains(retargeted))
          notifyDiagnosticsFileOpened(retargeted);
      }
      changed = true;
    }
  }

  if (changed && !m_restoringSession) {
    saveSettings();
  }
}

void MainWindow::openPathsFromCommandLine(const QStringList &paths) {
  for (const QString &path : paths) {
    QFileInfo info(path);
    if (!info.exists()) {
      continue;
    }

    if (info.isDir()) {
      const QString newRoot = info.absoluteFilePath();
      for (LightpadTabWidget *tabWidget : allTabWidgets()) {
        for (int i = tabWidget->count() - 1; i >= 0; --i) {
          const QString tabPath = tabWidget->getFilePath(i);
          if (tabPath.isEmpty() ||
              FileDirTreeModel::isInside(newRoot, tabPath)) {
            continue;
          }
          LightpadPage *page = tabWidget->getPage(i);
          if (page && page->getTextArea() &&
              page->getTextArea()->changesUnsaved()) {
            continue;
          }
          tabWidget->forceCloseTab(i);
        }
      }
      setProjectRootPath(newRoot);
      QDir::setCurrent(info.absoluteFilePath());
      setMainWindowTitle(info.fileName());
      if (fileQuickOpen) {
        fileQuickOpen->setRootDirectory(info.absoluteFilePath());
      }
    } else {
      openFileAndAddToNewTab(info.absoluteFilePath());
    }
  }
}

void MainWindow::on_actionToggle_Full_Screen_triggered() {
  const auto state = windowState();
  if (state & Qt::WindowFullScreen)
    setWindowState(state & ~Qt::WindowFullScreen);
  else
    setWindowState(state | Qt::WindowFullScreen);
}

void MainWindow::on_actionQuit_triggered() { close(); }

void MainWindow::undo() {
  if (auto *editor = getCurrentTextArea(); editor && !editor->isReadOnly())
    editor->undo();
}

void MainWindow::redo() {
  if (auto *editor = getCurrentTextArea(); editor && !editor->isReadOnly())
    editor->redo();
}

TextArea *MainWindow::getCurrentTextArea() {
  auto *tabs = currentTabWidget();
  auto *page = tabs ? tabs->getCurrentPage() : nullptr;
  return page ? page->getTextArea() : nullptr;
}

Theme MainWindow::getTheme() { return ThemeEngine::instance().classicTheme(); }

QFont MainWindow::getFont() { return settings.mainFont; }

TextAreaSettings MainWindow::getSettings() { return settings; }

void MainWindow::setTabWidth(int width) {
  updateAllTextAreas(&TextArea::setTabWidth, width);
  settings.tabWidth = width;
  SettingsManager::instance().setValue("tabWidth", width);
  saveSettings();
}

void MainWindow::on_actionToggle_Undo_triggered() { undo(); }

void MainWindow::on_actionToggle_Redo_triggered() { redo(); }

void MainWindow::on_actionIncrease_Font_Size_triggered() {
  stepEditorFontSize(1);
}

void MainWindow::on_actionDecrease_Font_Size_triggered() {
  stepEditorFontSize(-1);
}

void MainWindow::stepEditorFontSize(int steps) {
  if (steps == 0) {
    return;
  }
  const auto step =
      steps > 0 ? &TextArea::increaseFontSize : &TextArea::decreaseFontSize;
  for (int i = 0; i < qAbs(steps); ++i) {
    updateAllTextAreas(step);
  }
  if (!getCurrentTextArea()) {
    return;
  }
  settings.mainFont.setPointSize(getCurrentTextArea()->fontSize());
  updateInspectionFonts();
  SettingsManager::instance().setValue("fontSize",
                                       settings.mainFont.pointSize());
  SettingsManager::instance().saveSettings();
  settings.saveSettings(textAreaSettingsPath());
}

void MainWindow::on_actionReset_Font_Size_triggered() {
  updateAllTextAreas(&TextArea::setFontSize, defaultFontSize);
  if (!getCurrentTextArea()) {
    return;
  }
  settings.mainFont.setPointSize(getCurrentTextArea()->fontSize());
  updateInspectionFonts();
  SettingsManager::instance().setValue("fontSize",
                                       settings.mainFont.pointSize());
  SettingsManager::instance().saveSettings();
  settings.saveSettings(textAreaSettingsPath());
}

void MainWindow::on_actionCut_triggered() {

  if (auto *editor = getCurrentTextArea(); editor && !editor->isReadOnly())
    editor->cut();
}

void MainWindow::on_actionCopy_triggered() {

  if (auto *editor = getCurrentTextArea())
    editor->copy();
}

void MainWindow::on_actionPaste_triggered() {

  if (auto *editor = getCurrentTextArea(); editor && !editor->isReadOnly())
    editor->paste();
}

void MainWindow::on_actionNew_Window_triggered() {
  auto *window = new MainWindow();
  window->setAttribute(Qt::WA_DeleteOnClose);
}

void MainWindow::on_actionClose_Tab_triggered() {
  LightpadTabWidget *tabWidget = currentTabWidget();
  if (tabWidget) {
    tabWidget->requestCloseTab(tabWidget->currentIndex());
  }
}

void MainWindow::on_actionClose_All_Tabs_triggered() {
  currentTabWidget()->closeAllTabs();
}

void MainWindow::on_actionFind_in_file_triggered() {
  showFindReplace(true);
  if (findReplacePanel) {
    findReplacePanel->setGlobalMode(false);

    if (auto *area = getCurrentTextArea()) {
      const QString selected = area->textCursor().selectedText();
      if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator))
        findReplacePanel->setSearchText(selected);
    }

    TextArea *textArea = getCurrentTextArea();
    if (textArea && textArea->isVimModeEnabled() && textArea->vimMode()) {
      QString vimPattern = textArea->vimMode()->searchPattern();
      if (!vimPattern.isEmpty()) {
        QString searchTerm = vimPattern;
        searchTerm.remove("\\<");
        searchTerm.remove("\\>");
        searchTerm.remove("\\V");
        findReplacePanel->setSearchText(searchTerm);
      }
    }
    findReplacePanel->setFocusOnSearchBox();
  }
}

void MainWindow::on_actionFind_in_project_triggered() {
  showFindReplace(true);
  if (!findReplacePanel) {
    return;
  }

  QString projectPath = m_projectRootPath;
  if (projectPath.isEmpty()) {
    LightpadTabWidget *tabWidget = currentTabWidget();
    QString filePath = tabWidget
                           ? tabWidget->getFilePath(tabWidget->currentIndex())
                           : QString();
    if (!filePath.isEmpty()) {
      projectPath = QFileInfo(filePath).absolutePath();
    } else {
      projectPath = QDir::currentPath();
    }
  }

  findReplacePanel->setProjectPath(projectPath);
  findReplacePanel->setGlobalMode(true);
  findReplacePanel->setFocusOnSearchBox();
}

void MainWindow::on_actionNew_File_triggered() {
  currentTabWidget()->addNewTab();

  if (auto *textArea = getCurrentTextArea()) {
    textArea->setFocus(Qt::OtherFocusReason);
  }
}

void MainWindow::on_actionOpen_File_triggered() {
  QString folder = m_projectRootPath;
  if (const QString current = activeEditorFilePath(); !current.isEmpty())
    folder = QFileInfo(current).absolutePath();
  if (folder.isEmpty())
    folder = QDir::homePath();
  const QStringList filePaths =
      QFileDialog::getOpenFileNames(this, tr("Open Files"), folder);
  for (const QString &filePath : filePaths)
    openFileAndAddToNewTab(filePath);
}

void MainWindow::on_actionOpen_Project_triggered() {
  QString folderPath = QFileDialog::getExistingDirectory(
      this, tr("Open Project"),
      m_projectRootPath.isEmpty() ? QDir::homePath()
                                  : QFileInfo(m_projectRootPath).absolutePath(),
      QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
  openProject(folderPath);
}

void MainWindow::openProject(const QString &folderPath) {
  if (folderPath.isEmpty()) {
    return;
  }

  const QString normalizedCurrentRoot = QDir::cleanPath(m_projectRootPath);
  const QString normalizedNextRoot = QDir::cleanPath(folderPath);
  bool replacingProject = false;
  if (!normalizedCurrentRoot.isEmpty() &&
      normalizedCurrentRoot != normalizedNextRoot) {
    ThemedMessageBox confirmBox(this);
    confirmBox.setWindowTitle(tr("Replace Project"));
    confirmBox.setIcon(ThemedMessageBox::Question);
    confirmBox.setText(
        tr("A project is already open. Replace it with the selected project?"));
    confirmBox.setInformativeText(
        tr("Open editors from the current project will be closed and the "
           "workspace view will be reset."));
    confirmBox.setStandardButtons(ThemedMessageBox::Yes | ThemedMessageBox::No);
    confirmBox.setDefaultButton(ThemedMessageBox::No);

    if (confirmBox.exec() != ThemedMessageBox::Yes) {
      return;
    }

    for (LightpadTabWidget *tabWidget : allTabWidgets()) {
      if (tabWidget && !tabWidget->closeAllTabs()) {
        return;
      }
    }

    if (m_splitEditorContainer && m_splitEditorContainer->hasSplits() &&
        !m_splitEditorContainer->unsplitAll()) {
      return;
    }

    m_treeCurrentPath.clear();
    m_treeScrollValue = 0;
    m_treeScrollValueInitialized = false;
    replacingProject = true;
  }

  setProjectRootPath(folderPath);

  QDir::setCurrent(folderPath);
  if (terminalWidget) {
    if (replacingProject) {
      terminalWidget->resetForWorkspace(folderPath);
    } else {
      terminalWidget->setWorkingDirectory(folderPath);
    }
  }
  setMainWindowTitle(QFileInfo(folderPath).fileName());
  if (fileQuickOpen) {
    fileQuickOpen->setRootDirectory(folderPath);
  }
  if (m_globalSettingsLoaded && !m_restoringSession) {
    saveSettings();
  }
}

void MainWindow::on_actionSave_triggered() {
  if (auto *tabs = currentTabWidget())
    saveTab(tabs, tabs->currentIndex());
}

void MainWindow::on_actionSave_as_triggered() {
  if (auto *tabs = currentTabWidget())
    saveTabAs(tabs, tabs->currentIndex());
}

bool MainWindow::saveTab(LightpadTabWidget *tabs, int index, bool isAutoSave) {
  auto *page = tabs ? tabs->getPage(index) : nullptr;
  auto *editor = page ? page->getTextArea() : nullptr;
  if (!editor || editor->isReadOnly() || editor->isFilePreview() ||
      (isAutoSave && !editor->changesUnsaved()))
    return false;

  const QString path = page->getFilePath();
  if (path.isEmpty())
    return !isAutoSave && saveTabAs(tabs, index);

  if (checkExternalModification(path) ||
      editor->property(kStaleEditorProperty).toBool()) {
    if (isAutoSave || !handleExternalModification(path, false, editor))
      return false;
  }
  return writeEditor({tabs, index, editor}, path, isAutoSave);
}

bool MainWindow::saveTabAs(LightpadTabWidget *tabs, int index,
                           const QString &presetPath) {
  auto *page = tabs ? tabs->getPage(index) : nullptr;
  auto *editor = page ? page->getTextArea() : nullptr;
  if (!editor || editor->isReadOnly() || editor->isFilePreview())
    return false;

  QString filePath = presetPath;
  if (filePath.isEmpty())
    filePath = QFileDialog::getSaveFileName(this, tr("Save Document"),
                                            QDir::homePath());
  if (filePath.isEmpty())
    return false;

  const auto identity = [](const QString &path) {
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
  };
  const QString destination = identity(filePath);
  const QString previous = page->getFilePath();
  if (!previous.isEmpty() && identity(previous) == destination)
    return saveTab(tabs, index);

  for (auto *group : allTabWidgets()) {
    for (int i = 0; i < group->count(); ++i) {
      const QString otherPath = group->getFilePath(i);
      if (group->getPage(i) != page && !otherPath.isEmpty() &&
          identity(otherPath) == destination) {
        ThemedMessageBox::warning(
            this, tr("File Already Open"),
            tr("This destination is open in another editor. Choose a different "
               "path or close that editor before saving here."));
        return false;
      }
    }
  }

  // The old path and its conflict state stay with the tab until the write
  // succeeds. A stale pane can always save its edits under a different name.
  return writeEditor({tabs, index, editor}, filePath, false);
}

bool MainWindow::maybeSaveTab(LightpadTabWidget *tabWidget, int tabIndex) {
  if (!tabWidget) {
    return true;
  }
  LightpadPage *page = tabWidget->getPage(tabIndex);
  TextArea *textArea = page ? page->getTextArea() : nullptr;
  if (!textArea || !textArea->changesUnsaved()) {
    return true;
  }

  if (m_splitEditorContainer) {
    m_splitEditorContainer->setCurrentTabWidget(tabWidget);
  }
  tabWidget->setCurrentIndex(tabIndex);

  const QString filePath = tabWidget->getFilePath(tabIndex);
  const QString displayName = filePath.isEmpty()
                                  ? tabWidget->tabText(tabIndex)
                                  : QFileInfo(filePath).fileName();

  ThemedMessageBox msgBox(this);
  msgBox.setWindowTitle(tr("Unsaved Changes"));
  msgBox.setIcon(ThemedMessageBox::Warning);
  msgBox.setText(tr("Save changes to <b>%1</b> before closing?")
                     .arg(displayName.toHtmlEscaped()));
  msgBox.setInformativeText(
      tr("Your changes will be lost if you don't save them."));
  msgBox.setStandardButtons(ThemedMessageBox::Yes | ThemedMessageBox::No |
                            ThemedMessageBox::Cancel);
  msgBox.setButtonText(ThemedMessageBox::Yes, tr("Save"));
  msgBox.setButtonText(ThemedMessageBox::No, tr("Don't Save"));
  msgBox.setDefaultButton(ThemedMessageBox::Yes);
  const int result = msgBox.exec();

  if (result == ThemedMessageBox::No) {
    return true;
  }
  if (result != ThemedMessageBox::Yes) {
    return false;
  }

  const int currentPosition = tabWidget->indexOf(page);
  if (currentPosition < 0) {
    return true;
  }
  return saveTab(tabWidget, currentPosition) && !textArea->changesUnsaved();
}

bool MainWindow::save(const QString &filePath, bool isAutoSave) {
  const EditorTab target =
      isAutoSave ? autoSaveTarget(filePath) : findEditorTab(filePath);
  return target.editor && saveTab(target.tabs, target.index, isAutoSave);
}

bool MainWindow::saveModifiedFiles(SaveScope scope, const QString &folder) {
  // Decide which documents can be saved before writing any of them. Two
  // different drafts of a file need an explicit choice of pane.
  QHash<QString, TextArea *> drafts;
  QList<EditorTab> pending;
  for (auto *tabs : allTabWidgets()) {
    for (int i = 0; i < tabs->count(); ++i) {
      auto *page = tabs->getPage(i);
      auto *area = page ? page->getTextArea() : nullptr;
      if (!area || !area->changesUnsaved() ||
          (scope == SaveScope::NamedFiles && page->getFilePath().isEmpty()))
        continue;
      const QString path = QDir::cleanPath(page->getFilePath());
      if (scope == SaveScope::LatexProject &&
          ((!path.startsWith(folder + '/') &&
            path != m_latexPreviewPanel->sourcePath()) ||
           !LatexTools::isLatexFile(QFileInfo(path).suffix())))
        continue;
      if (!path.isEmpty()) {
        if (auto *other = drafts.value(path)) {
          if (documentText(other->document()) == documentText(area->document()))
            continue;
          ThemedMessageBox::warning(
              this, tr("Different Edits in Split Panes"),
              tr("Two panes have different edits to %1. Save the version you "
                 "want from its pane, or use Save As to keep both.")
                  .arg(QFileInfo(path).fileName().toHtmlEscaped()));
          return false;
        }
        drafts.insert(path, area);
      }
      pending.append({tabs, i, area});
    }
  }
  for (const EditorTab &tab : pending) {
    if (tab.editor->changesUnsaved() && !saveTab(tab.tabs, tab.index))
      return false;
  }
  return true;
}

MainWindow::EditorTab MainWindow::findEditorTab(const QString &filePath) const {
  const QList<EditorTab> tabs = editorTabs(filePath);
  LightpadTabWidget *current = currentTabWidget();
  const auto score = [current](const EditorTab &tab) {
    if (tab.editor->isFilePreview())
      return -1;
    const bool focused =
        tab.tabs == current && tab.index == current->currentIndex();
    // Edits based on an older version only count where the user is working.
    const bool hasEdits =
        tab.editor->document()->isModified() &&
        (focused || !tab.editor->property(kStaleEditorProperty).toBool());
    return (hasEdits ? 2 : 0) + (focused ? 1 : 0);
  };
  EditorTab best = tabs.value(0);
  for (const EditorTab &tab : tabs) {
    if (score(tab) > score(best)) {
      best = tab;
    }
  }
  return best;
}

QList<MainWindow::EditorTab>
MainWindow::editorTabs(const QString &filePath) const {
  QList<EditorTab> result;
  const QString normalizedPath = QDir::cleanPath(filePath);
  if (filePath.isEmpty()) {
    return result;
  }
  for (LightpadTabWidget *tabs : allTabWidgets()) {
    for (int i = 0; tabs && i < tabs->count(); ++i) {
      if (QDir::cleanPath(tabs->getFilePath(i)) != normalizedPath) {
        continue;
      }
      LightpadPage *page = tabs->getPage(i);
      if (page && page->getTextArea()) {
        result.append({tabs, i, page->getTextArea()});
      }
    }
  }
  return result;
}

bool MainWindow::writeEditor(const EditorTab &target, const QString &filePath,
                             bool isAutoSave) {
  TextArea *textArea = target.editor;
  if (!textArea || textArea->isReadOnly() || textArea->isFilePreview() ||
      (findReplacePanel && findReplacePanel->isBusy())) {
    if (!isAutoSave)
      statusBar()->showMessage(
          tr("This editor is read-only or a replacement batch is active."),
          5000);
    return false;
  }

  const QString normalizedPath = QDir::cleanPath(filePath);
  const QString previousPath = target.tabs->getFilePath(target.index);
  const bool saveAs = QDir::cleanPath(previousPath) != normalizedPath;

  const QString original = documentText(textArea->document());
  // An automatic save can come in the middle of a line. Cleaning up then would
  // remove the space or indentation that was just typed.
  const QString textToSave =
      isAutoSave
          ? original
          : normalizeEditorTextForSave(filePath,
                                       effectiveLanguageIdForFile(filePath),
                                       original, getTabWidth());
  auto format = editorFormat(textArea, previousPath);
  bool encodingChanged = false;
  const QByteArray bytes =
      FileOpenGuard::encodeText(textToSave, &format, &encodingChanged);
  const QString fileName = QFileInfo(filePath).fileName();
  QString writeError;
  if (!FileOpenGuard::writeFileAtomically(filePath, bytes, &writeError)) {
    const QString message =
        tr("Could not save %1: %2").arg(fileName, writeError);
    if (isAutoSave) {
      statusBar()->showMessage(message, 8000);
    } else {
      ThemedMessageBox::critical(this, tr("Save Failed"), message);
    }
    return false;
  }
  if (fileName.compare(QStringLiteral("CMakeLists.txt"), Qt::CaseInsensitive) ==
      0)
    invalidateRunTargetCache();
  if (saveAs) {
    target.tabs->setFilePath(target.index, filePath);
    unwatchOpenFileIfUnused(previousPath);
  }
  m_fileFormats.insert(normalizedPath, format);
  if (encodingChanged) {
    statusBar()->showMessage(
        tr("%1 now contains characters Latin-1 cannot store, so it was saved "
           "as UTF-8.")
            .arg(fileName),
        8000);
  }

  // A failed save must leave both the document and its undo history intact.
  if (original != textToSave)
    replaceEditorContentsKeepingUndo(textArea, textToSave);
  markEditorSaved(textArea);
  trackRecoveryEditor(textArea);
  // Other panes showing this file follow the save. One with its own unsaved
  // edits keeps them, but has to ask before it overwrites this version.
  for (const EditorTab &other : editorTabs(filePath)) {
    if (other.editor == textArea ||
        other.editor->document() == textArea->document()) {
      continue;
    }
    if (other.editor->isFilePreview()) {
      other.editor->setFilePreview(bytes);
    } else {
      if (other.editor->changesUnsaved()) {
        const QString otherText = documentText(other.editor->document());
        if (otherText != original && otherText != textToSave) {
          other.editor->setProperty(kStaleEditorProperty, true);
          continue;
        }
      }
      replaceEditorContentsKeepingUndo(other.editor, textToSave);
    }
    markEditorSaved(other.editor);
    trackRecoveryEditor(other.editor);
  }

  recordFileState(filePath, {bytes});
  watchOpenFile(filePath);

  const bool isCurrent = target.tabs == currentTabWidget() &&
                         target.index == target.tabs->currentIndex();
  target.tabs->setTabText(target.index, fileName);
  if (isCurrent) {
    setMainWindowTitle(fileName);
  }
  if (saveAs) {
    notifyDiagnosticsFileOpened(filePath);
    if (recentFilesManager)
      recentFilesManager->addFile(filePath);
    if (isCurrent)
      updateTabWidgetContext(target.tabs, target.index);
    if (!m_restoringSession)
      saveSettings();
  }
  if (problemsPanel) {
    problemsPanel->onFileSaved(filePath);
  }
  notifyDiagnosticsFileSaved(filePath, textArea);
  if (isCurrent) {
    showGitBlameForCurrentFile(isGitBlameEnabledForFile(filePath));
    updateInlineBlameForCurrentFile();
  }
  if (autoSaveManager) {
    autoSaveManager->markSaved(filePath);
  }
  if (testPanel) {
    testPanel->notifyFileSaved(filePath);
  }
  if (m_latexPreviewPanel) {
    m_latexPreviewPanel->onSourceSaved(filePath);
  }
  return true;
}

void MainWindow::recordFileState(const QString &filePath,
                                 const FileOpenGuard::FileContents &file) {
  const QString path = QDir::cleanPath(filePath);
  const QFileInfo info(path);
  // A capped preview must never replace a complete pane's baseline.
  if (file.truncated && m_fileFormats.contains(path))
    return;
  const QByteArray digest =
      file.truncated
          ? QByteArray()
          : QCryptographicHash::hash(file.bytes, QCryptographicHash::Sha256);
  m_fileStamps.insert(path, {info.lastModified(), info.size(), digest});
}

bool MainWindow::checkExternalModification(const QString &filePath,
                                           bool verifyContent) const {
  const QString path = QDir::cleanPath(filePath);
  const auto stamp = m_fileStamps.constFind(path);
  if (stamp == m_fileStamps.cend() || m_searchReplaceWrites.contains(path))
    return false;

  const QFileInfo info(path);
  if (!info.exists())
    return false;
  if (info.lastModified() != stamp->modified || info.size() != stamp->size)
    return true;
  if (!verifyContent || stamp->digest.isEmpty())
    return false;

  // Copy tools can preserve both size and modification time. Check the
  // original bytes before writing, without loading a second copy into memory.
  QFile file(path);
  QCryptographicHash hash(QCryptographicHash::Sha256);
  return !file.open(QIODevice::ReadOnly) || !hash.addData(&file) ||
         hash.result() != stamp->digest;
}

bool MainWindow::isFileOpenInEditor(const QString &filePath) const {
  return !editorTabs(filePath).isEmpty();
}

void MainWindow::setupOpenFileWatcher() {
  if (m_openFileWatcher)
    return;

  m_openFileWatcher = new QFileSystemWatcher(this);
  connect(m_openFileWatcher, &QFileSystemWatcher::fileChanged, this,
          [this](const QString &path) {
            // Atomic saves replace the watched file. Reattach and compare the
            // saved stamp, since an external write can follow our own save.
            QTimer::singleShot(100, this, [this, path]() {
              if (!isFileOpenInEditor(path) ||
                  m_searchReplaceWrites.contains(path))
                return;
              watchOpenFile(path);
              if (checkExternalModification(path))
                handleExternalModification(path, true);
            });
          });
}

void MainWindow::watchOpenFile(const QString &filePath) {
  if (filePath.isEmpty()) {
    return;
  }
  setupOpenFileWatcher();

  const QString normalizedPath = QDir::cleanPath(filePath);
  if (!QFileInfo::exists(normalizedPath) ||
      m_openFileWatcher->files().contains(normalizedPath)) {
    return;
  }
  m_openFileWatcher->addPath(normalizedPath);
}

MainWindow::EditorTab
MainWindow::autoSaveTarget(const QString &filePath) const {
  EditorTab target;
  for (const EditorTab &tab : editorTabs(filePath)) {
    if (!tab.editor->changesUnsaved() || tab.editor->isReadOnly() ||
        tab.editor->property(kStaleEditorProperty).toBool())
      continue;
    // A timer must never choose between independent edits.
    if (target.editor)
      return {};
    target = tab;
  }
  return target;
}

void MainWindow::updateAutoSave(const QString &filePath) {
  if (!autoSaveManager || filePath.isEmpty())
    return;
  if (autoSaveTarget(filePath).editor)
    autoSaveManager->markModified(filePath);
  else
    autoSaveManager->markSaved(filePath);
}

void MainWindow::unwatchOpenFileIfUnused(const QString &filePath) {
  if (filePath.isEmpty())
    return;

  updateAutoSave(filePath);
  const auto remaining = editorTabs(filePath);
  if (std::any_of(remaining.begin(), remaining.end(), [](const EditorTab &tab) {
        return !tab.editor->isFilePreview();
      }))
    return;

  const QString path = QDir::cleanPath(filePath);
  m_fileFormats.remove(path);
  if (m_documentVersions.contains(filePath))
    notifyDiagnosticsFileClosed(filePath);
  // A read-only preview still needs its own file watch and disk stamp.
  if (!remaining.isEmpty())
    return;

  if (m_openFileWatcher && m_openFileWatcher->files().contains(path))
    m_openFileWatcher->removePath(path);
  m_fileStamps.remove(path);
  m_externalChangePrompts.remove(path);
}

void MainWindow::recheckOpenFilesForExternalChanges() {
  QSet<QString> checkedPaths;
  for (LightpadTabWidget *tabWidget : allTabWidgets()) {
    if (!tabWidget) {
      continue;
    }
    for (int i = 0; i < tabWidget->count(); ++i) {
      const QString filePath = QDir::cleanPath(tabWidget->getFilePath(i));
      if (filePath.isEmpty() || checkedPaths.contains(filePath)) {
        continue;
      }
      checkedPaths.insert(filePath);
      if (checkExternalModification(filePath, false)) {
        handleExternalModification(filePath, true);
      }
    }
  }
}

bool MainWindow::isOpenFileModified(const QString &filePath) const {
  const QList<EditorTab> tabs = editorTabs(filePath);
  return std::any_of(tabs.begin(), tabs.end(), [](const EditorTab &tab) {
    return tab.editor->document()->isModified();
  });
}

bool MainWindow::handleExternalModification(const QString &filePath,
                                            bool allowOverwrite,
                                            TextArea *savingEditor) {
  const QString normalizedPath = QDir::cleanPath(filePath);
  if (normalizedPath.isEmpty() ||
      m_externalChangePrompts.contains(normalizedPath)) {
    return false;
  }

  const QString fileName = QFileInfo(normalizedPath).fileName();

  if (allowOverwrite && !isOpenFileModified(normalizedPath)) {
    if (reloadOpenFileFromDisk(normalizedPath))
      statusBar()->showMessage(
          tr("%1 changed on disk and was reloaded.").arg(fileName), 5000);
    return false;
  }

  m_externalChangePrompts.insert(normalizedPath);
  ThemedMessageBox msgBox(this);
  msgBox.setWindowTitle(tr("File Changed on Disk"));
  msgBox.setIcon(ThemedMessageBox::Warning);
  msgBox.setText(
      tr("<b>%1</b> has changed on disk.").arg(fileName.toHtmlEscaped()));
  msgBox.setInformativeText(
      allowOverwrite
          ? tr("You have unsaved changes. Choose Reload from Disk to discard "
               "them and take the new file, Overwrite to replace the disk file "
               "with the editor contents, or Cancel to decide later.")
          : tr("Choose Reload from Disk to take the new file, Overwrite to "
               "replace it with the editor contents, or Cancel to stop "
               "saving."));
  msgBox.setStandardButtons(ThemedMessageBox::Yes | ThemedMessageBox::No |
                            ThemedMessageBox::Cancel);
  msgBox.setButtonText(ThemedMessageBox::Yes, tr("Overwrite"));
  msgBox.setButtonText(ThemedMessageBox::No, tr("Reload from Disk"));
  msgBox.setDefaultButton(ThemedMessageBox::Cancel);
  const int result = msgBox.exec();
  m_externalChangePrompts.remove(normalizedPath);

  if (result == ThemedMessageBox::No) {
    reloadOpenFileFromDisk(normalizedPath,
                           savingEditor ? savingEditor
                                        : findEditorTab(normalizedPath).editor);
    return false;
  }
  if (result == ThemedMessageBox::Yes) {
    if (allowOverwrite) {
      writeOpenFileToDisk(normalizedPath);
      return false;
    }
    return true;
  }
  return false;
}

bool MainWindow::reloadOpenFileFromDisk(const QString &filePath,
                                        TextArea *discardEdits) {
  const auto tabs = editorTabs(filePath);
  if (tabs.isEmpty())
    return false;
  const bool full =
      std::any_of(tabs.begin(), tabs.end(), [](const EditorTab &tab) {
        return !tab.editor->isFilePreview();
      });
  const auto file = FileOpenGuard::readFileCapped(
      filePath, full ? 0 : FileOpenGuard::PreviewBytes);
  if (!file) {
    statusBar()->showMessage(tr("Cannot reload %1.").arg(filePath), 5000);
    return false;
  }
  QString text;
  if (full) {
    FileOpenGuard::TextFormat format;
    text = FileOpenGuard::decodeText(file->bytes, &format);
    m_fileFormats.insert(QDir::cleanPath(filePath), format);
  }

  if (discardEdits && discardEdits->changesUnsaved())
    BreakpointManager::instance().restoreMovedLines(filePath);
  for (const EditorTab &tab : tabs) {
    if (tab.editor->isFilePreview()) {
      tab.editor->setFilePreview(file->bytes, file->truncated);
    } else if (tab.editor != discardEdits && tab.editor->changesUnsaved()) {
      // Reloading one pane is not permission to discard another pane's work.
      tab.editor->setProperty(kStaleEditorProperty, true);
      continue;
    } else {
      replaceEditorContentsKeepingUndo(tab.editor, text);
    }
    markEditorSaved(tab.editor);
    trackRecoveryEditor(tab.editor);
  }

  recordFileState(filePath, *file);
  watchOpenFile(filePath);
  updateAutoSave(filePath);
  if (full)
    notifyDiagnosticsFileOpened(filePath);
  return true;
}

bool MainWindow::writeOpenFileToDisk(const QString &filePath) {
  return writeEditor(findEditorTab(filePath), filePath, false);
}

void MainWindow::formatCurrentDocument() {
  auto *tabs = currentTabWidget();
  auto *textArea = getCurrentTextArea();
  if (!textArea || textArea->isReadOnly())
    return;

  const QString filePath = tabs->getFilePath(tabs->currentIndex());
  if (filePath.isEmpty()) {
    ThemedMessageBox::information(
        this, "Format Document",
        "Please save the file first before formatting.");
    return;
  }

  if (!saveTab(tabs, tabs->currentIndex())) {
    statusBar()->showMessage(
        tr("Formatting cancelled because the file was not saved."), 5000);
    return;
  }

  FormatTemplateManager &manager = FormatTemplateManager::instance();

  if (manager.getAllTemplates().isEmpty()) {
    manager.loadTemplates();
  }

  QPair<QString, QStringList> command = manager.buildCommand(filePath);

  if (command.first.isEmpty()) {
    ThemedMessageBox::information(
        this, "Format Document",
        "No formatter found for this file type.\nUse Format > Edit Format "
        "Configurations to assign one.");
    return;
  }

  ensureProjectRootForPath(filePath);

  if (m_formatProcessFinishedConnection) {
    disconnect(m_formatProcessFinishedConnection);
    m_formatProcessFinishedConnection = {};
  }
  if (m_formatProcessErrorConnection) {
    disconnect(m_formatProcessErrorConnection);
    m_formatProcessErrorConnection = {};
  }

  FileFormatAssignment assignment = manager.getAssignmentForFile(filePath);

  QString workingDirectory = manager.getWorkingDirectory(filePath);
  QMap<QString, QString> customEnv = manager.getEnvironment(filePath);

  QString preFormatCommand = assignment.preFormatCommand.trimmed();
  if (!preFormatCommand.isEmpty()) {
    preFormatCommand = FormatTemplateManager::substituteCommandLineVariables(
        preFormatCommand, filePath);
  }
  QString postFormatCommand = assignment.postFormatCommand.trimmed();
  if (!postFormatCommand.isEmpty()) {
    postFormatCommand = FormatTemplateManager::substituteCommandLineVariables(
        postFormatCommand, filePath);
  }

  auto shellProgramAndArgs =
      [](const QString &commandText) -> QPair<QString, QStringList> {
#ifdef Q_OS_WIN
    return qMakePair(QString("cmd"), QStringList() << "/C" << commandText);
#else
    return qMakePair(QString("bash"), QStringList() << "-lc" << commandText);
#endif
  };

  struct FormatExecutionState {
    enum class Stage {
      PreFormat,
      Formatter,
      PostFormat,
    };

    Stage stage = Stage::Formatter;
    bool formatterRan = false;
    int formatterExitCode = 0;
    QString activeStageName;
  };

  QSharedPointer<FormatExecutionState> executionState =
      QSharedPointer<FormatExecutionState>::create();
  if (!preFormatCommand.isEmpty()) {
    executionState->stage = FormatExecutionState::Stage::PreFormat;
  }

  // A terminal of its own when the current one is running something: format
  // must not stop a program to print its output there.
  showTerminalPanel();
  Terminal *current = ensureTerminalWidget()->currentTerminal();
  Terminal *terminal =
      current && !current->hasActiveRunProcess() && !isTerminalBusy(current)
          ? current
          : launchTerminal(tr("Format"), workingDirectory, true);
  if (!terminal) {
    return;
  }
  delete terminal->findChild<QObject *>(QLatin1String(kLaunchChainName),
                                        Qt::FindDirectChildrenOnly);
  // Another launch taking over this terminal deletes the context, which
  // drops the connections below.
  auto *context = new QObject(terminal);
  context->setObjectName(QLatin1String(kLaunchChainName));
  QPointer<Terminal> formatTerminal(terminal);
  QPointer<QObject> formatContext(context);

  QPointer<TextArea> targetTextArea = textArea;
  QSharedPointer<std::function<void()>> finalizeExecution =
      QSharedPointer<std::function<void()>>::create();
  *finalizeExecution = [this, filePath, targetTextArea, executionState,
                        formatContext]() {
    if (m_formatProcessFinishedConnection) {
      disconnect(m_formatProcessFinishedConnection);
      m_formatProcessFinishedConnection = {};
    }
    if (m_formatProcessErrorConnection) {
      disconnect(m_formatProcessErrorConnection);
      m_formatProcessErrorConnection = {};
    }

    if (executionState->formatterRan &&
        executionState->formatterExitCode != 0) {
      LOG_WARNING(QString("Formatter exited with code %1")
                      .arg(executionState->formatterExitCode));
      ThemedMessageBox::warning(
          this, "Format Document",
          QString("Formatter exited with error code %1.\nCheck the "
                  "Terminal panel for details.")
              .arg(executionState->formatterExitCode));
    }

    if (formatContext) {
      formatContext->deleteLater();
    }
    if (!targetTextArea || !executionState->formatterRan) {
      return;
    }

    // Text typed while the formatter ran must not be replaced silently.
    if (!targetTextArea->changesUnsaved()) {
      reloadOpenFileFromDisk(filePath);
    } else if (checkExternalModification(filePath)) {
      handleExternalModification(filePath, true);
    }
  };

  QSharedPointer<std::function<void()>> runCurrentStage =
      QSharedPointer<std::function<void()>>::create();
  *runCurrentStage = [formatTerminal, executionState, preFormatCommand, command,
                      postFormatCommand, workingDirectory, customEnv,
                      shellProgramAndArgs]() {
    if (!formatTerminal) {
      return;
    }
    switch (executionState->stage) {
    case FormatExecutionState::Stage::PreFormat: {
      executionState->activeStageName = "pre-format command";
      QPair<QString, QStringList> shellCommand =
          shellProgramAndArgs(preFormatCommand);
      formatTerminal->executeCommand(shellCommand.first, shellCommand.second,
                                     workingDirectory, customEnv);
      return;
    }
    case FormatExecutionState::Stage::Formatter:
      executionState->activeStageName = "formatter";
      formatTerminal->executeCommand(command.first, command.second,
                                     workingDirectory, customEnv);
      return;
    case FormatExecutionState::Stage::PostFormat: {
      executionState->activeStageName = "post-format command";
      QPair<QString, QStringList> shellCommand =
          shellProgramAndArgs(postFormatCommand);
      formatTerminal->executeCommand(shellCommand.first, shellCommand.second,
                                     workingDirectory, customEnv);
      return;
    }
    }
  };

  m_formatProcessFinishedConnection = connect(
      terminal, &Terminal::processFinished, context,
      [this, executionState, postFormatCommand, runCurrentStage,
       finalizeExecution](int exitCode) {
        if (executionState->stage == FormatExecutionState::Stage::PreFormat) {
          if (exitCode != 0) {
            ThemedMessageBox::warning(
                this, "Format Document",
                QString("Pre-format command failed with exit code %1.\nCheck "
                        "the Terminal panel for details.")
                    .arg(exitCode));
            (*finalizeExecution)();
            return;
          }

          executionState->stage = FormatExecutionState::Stage::Formatter;
          (*runCurrentStage)();
          return;
        }

        if (executionState->stage == FormatExecutionState::Stage::Formatter) {
          executionState->formatterRan = true;
          executionState->formatterExitCode = exitCode;

          if (!postFormatCommand.isEmpty()) {
            executionState->stage = FormatExecutionState::Stage::PostFormat;
            (*runCurrentStage)();
            return;
          }

          (*finalizeExecution)();
          return;
        }

        if (executionState->stage == FormatExecutionState::Stage::PostFormat) {
          if (exitCode != 0) {
            ThemedMessageBox::warning(
                this, "Format Document",
                QString("Post-format command failed with exit code %1.\nCheck "
                        "the Terminal panel for details.")
                    .arg(exitCode));
          }
          (*finalizeExecution)();
          return;
        }
      });

  m_formatProcessErrorConnection = connect(
      terminal, &Terminal::processError, context,
      [this, executionState, finalizeExecution](const QString &errorMessage) {
        ThemedMessageBox::warning(
            this, "Format Document",
            QString("Failed to start %1.\n\n%2")
                .arg(executionState->activeStageName, errorMessage));
        (*finalizeExecution)();
      });

  (*runCurrentStage)();
}

void MainWindow::closeCurrentTab() {
  LightpadTabWidget *tabWidget = currentTabWidget();
  if (tabWidget)
    tabWidget->requestCloseTab(tabWidget->currentIndex());
}

void MainWindow::setupTabWidgetConnections(LightpadTabWidget *tabWidget) {
  if (!tabWidget || tabWidget->property("mainWindowConnected").toBool()) {
    return;
  }
  tabWidget->setProperty("mainWindowConnected", true);
  connect(tabWidget, &LightpadTabWidget::editorClosed, this,
          [this, tabWidget](QPlainTextEdit *editor) {
            if (m_documentRecovery)
              m_documentRecovery->forget(editor);
            // Another pane may still hold the edits.
            QString path;
            for (int i = 0; i < tabWidget->count(); ++i) {
              LightpadPage *page = tabWidget->getPage(i);
              if (page && page->getTextArea() == editor)
                path = tabWidget->getFilePath(i);
            }
            const auto panes = editorTabs(path);
            if (editor->document()->isModified() &&
                std::none_of(panes.begin(), panes.end(),
                             [editor](const EditorTab &pane) {
                               return pane.editor != editor &&
                                      pane.editor->changesUnsaved();
                             }))
              BreakpointManager::instance().restoreMovedLines(path);
            m_closingTab.line = editor->textCursor().blockNumber();
            m_closingTab.column = editor->textCursor().positionInBlock();
          });

  tabWidget->setCloseGuard([this](LightpadTabWidget *owner, int index) {
    return maybeSaveTab(owner, index);
  });
  QObject::connect(tabWidget, &QTabWidget::currentChanged, this,
                   [this, tabWidget](int index) {
                     QWidget *page = tabWidget->widget(index);
                     if (page && page != m_vimCurrentPage &&
                         index < tabWidget->count() - 1) {
                       m_vimAlternatePage = m_vimCurrentPage;
                       m_vimCurrentPage = page;
                     }
                     updateTabWidgetContext(tabWidget, index);
                     if (m_globalSettingsLoaded && !m_restoringSession) {
                       saveSettings();
                     }
                   });
  QObject::connect(tabWidget, &LightpadTabWidget::tabClosed, this,
                   [this](const QString &filePath) {
                     rememberClosedTab(filePath);
                     unwatchOpenFileIfUnused(filePath);
                     if (findReplacePanel) {
                       findReplacePanel->setTextArea(getCurrentTextArea());
                     }
                     QTimer::singleShot(0, this, [this]() {
                       if (m_globalSettingsLoaded && !m_restoringSession) {
                         saveSettings();
                       }
                     });
                   });
}

void MainWindow::updateTabWidgetContext(LightpadTabWidget *tabWidget,
                                        int index) {
  if (!tabWidget || tabWidget != currentTabWidget()) {
    return;
  }

  setMainWindowTitle(tabWidget->tabText(index));
  refreshLaunchButtons();

  QString filePath = tabWidget->getFilePath(index);
  if (!filePath.isEmpty() && !tabWidget->isViewerTab(index)) {
    watchOpenFile(filePath);
    if (checkExternalModification(filePath, false)) {
      handleExternalModification(filePath, true);
    }
  }
  setupTextArea();

  if (findReplacePanel) {
    findReplacePanel->setTextArea(getCurrentTextArea());
  }

  auto *page = tabWidget->getPage(index);
  if (page) {
    auto *view = qobject_cast<LightpadTreeView *>(page->getTreeView());
    if (view) {
      registerTreeView(view);
    }
    if (!filePath.isEmpty()) {
      page->revealPath(filePath);
    }
  }
  updateBreadcrumb(filePath);

  updatePythonEnvironmentLabel();
  refreshTestTargetButton();
  syncViewToggleActionStates();
  if (problemsPanel && !filePath.isEmpty()) {
    problemsPanel->setCurrentFilePath(filePath);
  }
  refreshProblemsStatusForCurrentFile();
  if (m_languageFeatureManager && !filePath.isEmpty() && page &&
      page->getTextArea() && !page->getTextArea()->isFilePreview()) {
    const QString languageId = effectiveLanguageIdForFile(filePath);
    switch (m_languageFeatureManager->serverHealth(languageId)) {
    case ServerHealthStatus::Starting:
      updateLspStatusLabel(languageId, "starting");
      break;
    case ServerHealthStatus::Running:
      updateLspStatusLabel(languageId, "running");
      break;
    case ServerHealthStatus::Error:
      updateLspStatusLabel(languageId, "error");
      break;
    case ServerHealthStatus::Stopped:
      updateLspStatusLabel(languageId, "stopped");
      break;
    default:
      if (m_lspStatusLabel) {
        m_lspStatusLabel->setVisible(false);
      }
      break;
    }
  } else if (m_lspStatusLabel) {
    m_lspStatusLabel->setVisible(false);
  }
}

void MainWindow::applyTabWidgetTheme(LightpadTabWidget *tabWidget) {
  if (!tabWidget) {
    return;
  }
  const Theme theme = getTheme();
  tabWidget->setTheme(theme.backgroundColor.name(),
                      theme.foregroundColor.name(), theme.surfaceColor.name(),
                      theme.accentSoftColor.name(), theme.accentColor.name(),
                      theme.borderColor.name());
}

void MainWindow::setupTabWidget() {
  applyTabWidgetTheme(ui->tabWidget);
  setupTabWidgetConnections(ui->tabWidget);
  updateTabWidgetContext(ui->tabWidget, 0);
}

void MainWindow::setupCompletionSystem() {
  m_completionEngine = new CompletionEngine(this);
  auto &providers = m_completionEngine->localProviders();
  providers.registerProvider(std::make_shared<KeywordCompletionProvider>());
  providers.registerProvider(std::make_shared<SnippetCompletionProvider>());
  providers.registerProvider(std::make_shared<PluginCompletionProvider>());
  registerSqlCompletion();
  m_lspCompletionProvider = std::make_shared<LspCompletionProvider>(nullptr);
  providers.registerProvider(m_lspCompletionProvider);
}

void MainWindow::refreshEditorActions() {
  auto *editor = getCurrentTextArea();
  const bool editable = editor && !editor->isReadOnly();
  for (auto *action :
       {ui->actionSave, ui->actionSave_as, ui->actionCut, ui->actionPaste,
        ui->actionToggle_Undo, ui->actionToggle_Redo, ui->actionFormat_Document,
        ui->actionToggle_Line_Comment, ui->actionMove_Line_Up,
        ui->actionMove_Line_Down, ui->actionDuplicate_Line_Down,
        ui->actionDuplicate_Line_Up, ui->actionTransform_Uppercase,
        ui->actionTransform_Lowercase, ui->actionTransform_Title_Case,
        ui->actionSort_Lines_Ascending, ui->actionSort_Lines_Descending})
    action->setEnabled(editable);
  ui->actionCopy->setEnabled(editor);
}

void MainWindow::setupTextArea() {
  refreshEditorActions();
  if (m_completionEngine)
    m_completionEngine->cancelPendingRequests();
  if (auto *textArea = getCurrentTextArea()) {
    textArea->setMainWindow(this);
    textArea->setFont(settings.mainFont);
    textArea->setTabWidth(settings.tabWidth);
    textArea->setVimModeEnabled(settings.vimModeEnabled);
    trackRecoveryEditor(textArea);

    if (!textArea->property("editorHooksInstalled").toBool()) {
      auto *page = currentTabWidget()->getCurrentPage();
      connect(textArea->document(), &QTextDocument::modificationChanged, this,
              [this, page]() { updateAutoSave(page->getFilePath()); });
      connect(textArea, &QPlainTextEdit::textChanged, this,
              [this, page, textArea]() {
                const QString path = page->getFilePath();
                if (m_languageFeatureManager && !path.isEmpty() &&
                    !textArea->isFilePreview())
                  notifyDiagnosticsFileChanged(path, textArea);
              });
      textArea->setProperty("editorHooksInstalled", true);
    }

    ensureStatusLabels();
    connectVimMode(textArea);
    if (m_editorIntelligence)
      m_editorIntelligence->setEditor(textArea);

    if (m_completionEngine) {
      textArea->setCompletionEngine(m_completionEngine);
      LightpadTabWidget *tabWidget = currentTabWidget();
      QString filePath = tabWidget->getFilePath(tabWidget->currentIndex());
      if (m_lspCompletionProvider) {
        LspClient *client =
            (m_languageFeatureManager && !filePath.isEmpty())
                ? m_languageFeatureManager->clientForFile(filePath)
                : nullptr;
        m_lspCompletionProvider->setClient(client);
      }
      if (filePath.isEmpty()) {
        // Keep a language that was chosen for this unsaved document.
        const QString languageId = textArea->language();
        textArea->setLanguage(languageId);
        textArea->updateSyntaxHighlightTags("", languageId);
        QString displayName = LanguageCatalog::displayName(languageId);
        setLanguageHighlightLabel(displayName.isEmpty() ? "Normal Text"
                                                        : displayName);
      } else {
        applyHighlightForFile(filePath);
      }
    }
  } else {
    if (m_lspCompletionProvider)
      m_lspCompletionProvider->setClient(nullptr);
    disconnectVimMode();
    setLanguageHighlightLabel({});
    if (vimStatusLabel)
      vimStatusLabel->hide();
  }
}
