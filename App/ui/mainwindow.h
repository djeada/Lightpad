#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QDateTime>
#include <QDialog>
#include <QHash>
#include <QJsonObject>
#include <QListView>
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <memory>

#include "../core/io/fileopenguard.h"
#include "../core/navigationhistory.h"
#include "../filetree/projectsearch.h"
#include "../run_templates/launchplanner.h"
#include "../run_templates/runtargetresolver.h"
#include "../settings/textareasettings.h"
#include "../settings/theme.h"

class DocumentRecovery;
class DocumentRecoveryDialog;
class DebugSession;
class Terminal;
class TerminalTabWidget;
class Popup;
class FindReplacePanel;
class TextArea;
class ThemeDefinition;
class Preferences;
class CompletionEngine;
class QTreeView;
class QModelIndex;
class SplitEditorContainer;
class LightpadTabWidget;
class ImageViewer;
class GitIntegration;
class GitFileSystemModel;
class SourceControlPanel;
class ConflictCenterPanel;
class ConflictResolverView;
class QDockWidget;
class QMenu;
class QFileSystemWatcher;
class VimMode;
struct ShellProfile;
class LightpadTreeView;
class DebugPanel;
class TestPanel;
class DatabasePanel;
class SymbolNavigationService;
class DiagnosticsManager;
class LanguageFeatureManager;
class EditorIntelligence;
class ReferencesDialog;
struct LspLocation;
struct LspWorkspaceEdit;
class LspCompletionProvider;
class NotificationManager;
class MarkdownPreviewPanel;
class LatexPreviewPanel;
struct TestConfiguration;
struct PythonBackendProject;
struct DefinitionTarget;
class AiDebugCollector;
class AiGhostText;
class AiPanel;
class AiPathPolicy;
class AiWorkspace;
struct AiDebugSnapshot;
struct AiTestTarget;
struct DbResultSet;
struct TestResult;
#ifdef HAVE_PDF_SUPPORT
class PdfViewer;
#endif

enum class Dialog {
  shortcuts,
  runConfiguration,
  formatConfiguration,
  debugConfiguration
};

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow {
  Q_OBJECT

public:
  explicit MainWindow(QWidget *parent = nullptr);
  ~MainWindow() override;
  void keyPressEvent(QKeyEvent *event) override;

  void stepEditorFontSize(int steps);
  bool eventFilter(QObject *watched, QEvent *event) override;
  void openFileAndAddToNewTab(QString path, bool reuseAnyGroup = true);
  void openPathsFromCommandLine(const QStringList &paths);
  void closeTabPage(QString filePath);
  void retargetOpenPaths(const QString &oldPath, const QString &newPath);
  bool preparePathsForRemoval(const QStringList &paths);
  void setRowCol(int row, int col);
  void setTabWidth(int width);
  void setTabWidthLabel(QString text);
  void setLanguageHighlightLabel(QString text);
  void setTheme(Theme theme);
  void setTheme(const ThemeDefinition &theme);
  void applyActiveTheme();
  void setScanlineEffectEnabled(bool enabled);
  void setFont(QFont font);
  void showLineNumbers(bool flag);
  void setAutoIndent(bool flag);
  void highlihtCurrentLine(bool flag);
  void highlihtMatchingBracket(bool flag);
  void setAutoSaveEnabled(bool enabled);
  bool isAutoSaveEnabled() const;
  void runCurrentScript();
  void formatCurrentDocument();
  int getTabWidth();
  int getFontSize();
  TextArea *getCurrentTextArea();
  Theme getTheme();
  QFont getFont();
  TextAreaSettings getSettings();
  void applyLanguageOverride(const QString &languageId);
  void showGitBlameForCurrentFile(bool enable);
  bool isGitBlameEnabledForFile(const QString &filePath) const;
  void setGitBlameEnabledForFile(const QString &filePath, bool enabled);
  void setInlineBlameEnabled(bool enabled);
  bool isInlineBlameEnabled() const;
  void updateInlineBlameForCurrentFile();
  void updateGitStatusBar();
  void updateGitGutterForCurrentFile(const QString &path = QString());
  void updateHeatmapForCurrentFile();
  void updateCodeLensForCurrentFile();
  void showFileHistory();
  void showGitCommit(const QString &hash);
  void openReadOnlyTab(const QString &content, const QString &title,
                       const QString &originalFilePath);
  LightpadTabWidget *currentTabWidget() const;
  void goToDefinitionAtCursor();
  void renameSymbolAtCursor();
  // Changes files as a language server asked for; returns how many changes.
  int applyWorkspaceEdit(const LspWorkspaceEdit &edit);
  // What the language server can do at the cursor, for menus.
  QList<QAction *> codeActions() const { return m_codeActions; }
  // `proposal` is reviewed as it is; without one a model is asked.
  void editWithAi(const QString &proposal = QString(), bool symbol = false);
  void explainSelectionWithAi();
  void addSelectionToAiChat();
  QWidget *createAiSettingsPage(QWidget *parent);
  void runFileByPath(const QString &filePath);
  void debugFileByPath(const QString &filePath);
  bool requestLspHover(TextArea *area, int line, int column,
                       const QPoint &globalPos, QWidget *anchor,
                       const QRect &anchorRect);
  bool requestDebugHover(const QString &expression, const QPoint &globalPos,
                         QWidget *anchor, const QRect &anchorRect);

  void flushPendingLanguageServerChanges(const QString &filePath);

  QString runSourceFilePath() const;

  QString pinnedRunFilePath() const { return m_pinnedRunFilePath; }
  void setPinnedRunFilePath(const QString &filePath);
  void openRunConfigurationForFile(const QString &filePath);
  void runTestsForPath(const QString &filePath);
  void revealPathInFileManager(const QString &path);
  void openTerminalAtPath(const QString &path);

  RunTarget currentRunTarget();

private slots:
  void on_actionQuit_triggered();
  void on_actionToggle_Full_Screen_triggered();
  void on_actionToggle_Undo_triggered();
  void on_actionToggle_Redo_triggered();
  void on_actionIncrease_Font_Size_triggered();
  void on_actionDecrease_Font_Size_triggered();
  void on_actionReset_Font_Size_triggered();
  void on_actionSelect_All_triggered();
  void on_actionToggle_Line_Comment_triggered();
  void on_actionMove_Line_Up_triggered();
  void on_actionMove_Line_Down_triggered();
  void on_actionDuplicate_Line_Down_triggered();
  void on_actionDuplicate_Line_Up_triggered();
  void on_actionCut_triggered();
  void on_actionCopy_triggered();
  void on_actionPaste_triggered();
  void on_actionNew_Window_triggered();
  void on_actionClose_Tab_triggered();
  void on_actionClose_All_Tabs_triggered();
  void on_actionFind_in_file_triggered();
  void on_actionFind_in_project_triggered();
  void on_actionNew_File_triggered();
  void on_actionOpen_File_triggered();
  void on_actionOpen_Project_triggered();
  void openProject(const QString &folderPath);
  void on_actionSave_triggered();
  void on_actionSave_as_triggered();
  void on_actionReplace_in_file_triggered();
  void on_actionReplace_in_project_triggered();
  void on_languageHighlight_clicked();
  void on_actionAbout_triggered();
  void on_actionAbout_Qt_triggered();
  void on_tabWidth_clicked();
  void on_actionKeyboard_shortcuts_triggered();
  void on_actionPreferences_triggered();
  void showThemeGallery();
  void on_runButton_clicked();
  void on_debugButton_clicked();
  void on_actionRun_file_name_triggered();
  void on_actionDebug_file_name_triggered();
  void on_actionStart_Debug_Configuration_triggered();
  void on_actionEdit_Configurations_triggered();
  void on_actionEdit_Debug_Configurations_triggered();
  void on_magicButton_clicked();
  void on_actionFormat_Document_triggered();
  void on_actionEdit_Format_Configurations_triggered();
  void on_actionGo_to_Line_triggered();
  void on_actionToggle_Minimap_triggered();
  void on_actionSplit_Horizontally_triggered();
  void on_actionSplit_Vertically_triggered();
  void on_actionClose_Editor_Group_triggered();
  void on_actionFocus_Next_Group_triggered();
  void on_actionFocus_Previous_Group_triggered();
  void on_actionUnsplit_All_triggered();
  void on_actionToggle_Explorer_triggered();
  void on_actionToggle_Terminal_triggered();
  void on_actionToggle_Source_Control_triggered();
  void on_actionToggle_Merge_Conflicts_triggered();
  void on_actionToggle_Test_Panel_triggered();
  void on_actionToggle_Problems_triggered();

  void on_actionPreview_Markdown_triggered();
  void previewLatexDocument();
#ifdef HAVE_PDF_SUPPORT
  void syncLatex(const QString &pdf);
#endif

  void on_actionOpen_To_Side_triggered();

  void on_actionGit_Log_triggered();
  void on_actionGit_Objects_triggered();
  void on_actionGit_Compare_triggered();
  void on_actionGit_File_History_triggered();
  void on_actionGit_Provenance_triggered();

public:
  void showGitWorkbench();

  void showCompareAnything(const QString &baseRef = QString(),
                           const QString &compareRef = QString(),
                           const QString &filePath = QString());

private slots:
  void on_actionGit_Rebase_triggered();
  void on_actionGit_Workbench_triggered();
  void showGitObjects(const QString &hash = QString());
  void on_actionToggle_Heatmap_triggered(bool checked);
  void on_actionToggle_CodeLens_triggered(bool checked);

  void on_actionTransform_Uppercase_triggered();
  void on_actionTransform_Lowercase_triggered();
  void on_actionTransform_Title_Case_triggered();
  void on_actionSort_Lines_Ascending_triggered();
  void on_actionSort_Lines_Descending_triggered();

  void on_actionToggle_Word_Wrap_triggered();
  void on_actionToggle_Vim_Mode_triggered();
  void on_actionFold_Current_triggered();
  void on_actionUnfold_Current_triggered();
  void on_actionFold_All_triggered();
  void on_actionUnfold_All_triggered();
  void on_actionFold_Comments_triggered();
  void on_actionUnfold_Comments_triggered();

private:
  void showGitBrowser(bool history, const QString &hash = QString());

  friend class AutoSaveManager;
  friend class TestMainWindow;
  friend class AiEditorWorkspace;
  friend class SmokeTest;
  friend class FindReplacePanel;
  Ui::MainWindow *ui;
  Popup *popupTabWidth = nullptr;
  Preferences *preferences = nullptr;
  FindReplacePanel *findReplacePanel = nullptr;
  TerminalTabWidget *terminalWidget = nullptr;
  QDockWidget *m_terminalDock = nullptr;
  QDockWidget *m_problemsDock = nullptr;
  CompletionEngine *m_completionEngine = nullptr;
  TextAreaSettings settings;
  QString highlightLanguage;
  QFont font;

  class CommandPalette *commandPalette = nullptr;
  class ProblemsPanel *problemsPanel = nullptr;
  class GoToLineDialog *goToLineDialog = nullptr;
  class GoToSymbolDialog *goToSymbolDialog = nullptr;
  class FileQuickOpen *fileQuickOpen = nullptr;
  class RecentFilesDialog *recentFilesDialog = nullptr;
  class QLabel *problemsStatusLabel = nullptr;
  class QLabel *vimStatusLabel = nullptr;
  class QToolButton *m_pythonEnvLabel = nullptr;
  bool m_vimCommandPanelActive = false;
  QPointer<VimMode> m_connectedVimMode;
  QPointer<QWidget> m_vimAlternatePage;
  QPointer<QWidget> m_vimCurrentPage;
  class BreadcrumbWidget *breadcrumbWidget = nullptr;
  class RecentFilesManager *recentFilesManager = nullptr;

  class NavigationHistory *navigationHistory = nullptr;

  SymbolNavigationService *m_symbolNavService = nullptr;
  int m_externalDefinitionGeneration = 0;

  class AutoSaveManager *autoSaveManager = nullptr;
  DocumentRecovery *m_documentRecovery = nullptr;
  QPointer<DocumentRecoveryDialog> m_documentRecoveryDialog;
  void setupDocumentRecovery();
  void setupWorkspaceChrome();
  void trackRecoveryEditor(TextArea *area);
  void showDocumentRecovery();
  struct FileStamp {
    QDateTime modified;
    qint64 size;
    QByteArray digest;
  };
  QHash<QString, FileStamp> m_fileStamps;
  QFileSystemWatcher *m_openFileWatcher = nullptr;
  QSet<QString> m_externalChangePrompts;
  QSet<QString> m_searchReplaceWrites;
  GitIntegration *m_gitIntegration = nullptr;
  SourceControlPanel *sourceControlPanel = nullptr;
  QDockWidget *sourceControlDock = nullptr;
  ConflictCenterPanel *conflictCenterPanel = nullptr;
  QDockWidget *conflictCenterDock = nullptr;

  QString m_rawConflictOpenPath;
  QSet<QString> m_blameEnabledFiles;
  bool m_inlineBlameEnabled = false;
  bool m_heatmapEnabled = false;
  bool m_codeLensEnabled = false;

  class QLabel *m_gitBranchLabel = nullptr;
  class QLabel *m_gitSyncLabel = nullptr;
  class QLabel *m_gitDirtyLabel = nullptr;
  QMenu *m_testTargetMenu = nullptr;
  QMenu *m_debugTargetMenu = nullptr;
  QMenu *m_runTargetMenu = nullptr;
  QTimer m_gitStatusBarTimer;
  // Typing can move breakpoints many times a second.
  QTimer m_breakpointSaveTimer;
  // Sizes to restore while the window grows to its full size.
  QJsonObject m_panelSizes;
  DebugPanel *debugPanel = nullptr;
  QDockWidget *debugDock = nullptr;
  TestPanel *testPanel = nullptr;
  QDockWidget *testDock = nullptr;
  MarkdownPreviewPanel *m_markdownPreviewPanel = nullptr;
  QDockWidget *m_markdownPreviewDock = nullptr;
  LatexPreviewPanel *m_latexPreviewPanel = nullptr;
  QDockWidget *m_latexPreviewDock = nullptr;
  QLabel *m_testStatusLabel = nullptr;
  DatabasePanel *databasePanel = nullptr;
  QDockWidget *databaseDock = nullptr;
  std::shared_ptr<AiWorkspace> m_aiWorkspace;
  AiPanel *aiPanel = nullptr;
  QDockWidget *aiDock = nullptr;
  QMenu *m_aiMenu = nullptr;
  QAction *m_aiToggleAction = nullptr;
  QAction *m_aiExplainStopAction = nullptr;
  QToolButton *m_aiStatusButton = nullptr;
  AiDebugCollector *m_aiDebugCollector = nullptr;
  std::shared_ptr<AiDebugSnapshot> m_aiDebugSnapshot;
  QToolButton *m_databaseStatusButton = nullptr;
  QMenu *m_databaseMenu = nullptr;
  QMenu *m_databaseConnectionsMenu = nullptr;
  QAction *m_databaseToggleAction = nullptr;
  QString m_activeDebugSessionId;
  bool m_debugStartInProgress = false;

  QString m_pinnedRunFilePath;

  QString m_preferredCMakeTarget;

  QString m_preferredCMakeTargetRoot;

  QString m_lastBuildDirectory;

  bool m_buildInProgress = false;

  QString m_cachedRunTargetKey;
  RunTarget m_cachedRunTarget;

  DiagnosticsManager *m_diagnosticsManager = nullptr;
  LanguageFeatureManager *m_languageFeatureManager = nullptr;
  std::shared_ptr<LspCompletionProvider> m_lspCompletionProvider;
  NotificationManager *m_notificationManager = nullptr;
  class HackerScanlineOverlay *m_scanlineOverlay = nullptr;
  class QToolButton *m_lspStatusLabel = nullptr;
  QString m_lspStatusLanguageId;
  QString m_lspStatusState;
  QMap<QString, int> m_documentVersions;
  QMap<QString, QTimer *> m_diagnosticsChangeTimers;
  // Editors with changes that the language server has not seen. Their text is
  // read when it is sent, not on every key.
  QMap<QString, QPointer<TextArea>> m_pendingDiagnosticsEditors;
  EditorIntelligence *m_editorIntelligence = nullptr;
  ReferencesDialog *m_referencesDialog = nullptr;
  QList<QAction *> m_codeActions;
  void setupEditorIntelligence();
  void showLocations(const QString &title, const QList<LspLocation> &locations);
  QMetaObject::Connection m_breakpointsSetConnection;
  QMetaObject::Connection m_breakpointChangedConnection;
  QHash<QString, QPointer<Terminal>> m_debugTerminals;
  QMetaObject::Connection m_sessionTerminatedConnection;
  QMetaObject::Connection m_sessionErrorConnection;
  QMetaObject::Connection m_sessionStateConnection;
  QMetaObject::Connection m_markdownPreviewTextConnection;
  QMetaObject::Connection m_markdownPreviewScrollConnection;
  QMetaObject::Connection m_formatProcessFinishedConnection;
  QMetaObject::Connection m_formatProcessErrorConnection;

  SplitEditorContainer *m_splitEditorContainer = nullptr;

  void undo();
  void redo();
  bool save(const QString &filePath, bool isAutoSave = false);
  bool saveTab(LightpadTabWidget *tabs, int index, bool isAutoSave = false);
  enum class SaveScope { NamedFiles, AllEditors, LatexProject };
  bool saveModifiedFiles(SaveScope scope, const QString &folder = {});
  bool saveTabAs(LightpadTabWidget *tabWidget, int tabIndex,
                 const QString &presetPath = QString());
  void openVimSession(bool neovim);
  void showVimSetup(bool neovim = false, const QString &error = {});
  void launchVimSession(const ShellProfile &profile, const QString &directory,
                        const QString &title);
  QString resolveVimPath(const QString &path) const;
  void handleVimEditorCommand(TextArea *textArea, const QString &command);
  bool maybeSaveTab(LightpadTabWidget *tabWidget, int tabIndex);
  void updateAutoSave(const QString &filePath);
  FileOpenGuard::TextFormat editorFormat(TextArea *editor,
                                         const QString &path) const;
  void recordFileState(const QString &filePath,
                       const FileOpenGuard::FileContents &file);
  bool checkExternalModification(const QString &filePath,
                                 bool verifyContent = true) const;
  bool isFileOpenInEditor(const QString &filePath) const;
  void setupOpenFileWatcher();
  void watchOpenFile(const QString &filePath);
  void unwatchOpenFileIfUnused(const QString &filePath);
  void recheckOpenFilesForExternalChanges();
  bool isOpenFileModified(const QString &filePath) const;
  bool handleExternalModification(const QString &filePath, bool allowOverwrite,
                                  TextArea *savingEditor = nullptr);
  bool reloadOpenFileFromDisk(const QString &filePath,
                              TextArea *discardEdits = nullptr);
  bool writeOpenFileToDisk(const QString &filePath);

  struct EditorTab {
    LightpadTabWidget *tabs = nullptr;
    int index = -1;
    TextArea *editor = nullptr;
  };
  // Text editors (never viewers) showing the file.
  QList<EditorTab> editorTabs(const QString &filePath) const;
  // The one a save should write: the current tab, else one with edits.
  EditorTab findEditorTab(const QString &filePath) const;
  EditorTab autoSaveTarget(const QString &filePath) const;
  bool writeEditor(const EditorTab &target, const QString &filePath,
                   bool isAutoSave);
  void showFindReplace(bool onlyFind = true);
  void openDialog(Dialog dialog);
  void openConfigurationDialog();
  void openFormatConfigurationDialog();
  void openDebugConfigurationDialog();
  void openTestConfigurationDialog();
  void openShortcutsDialog();
  TerminalTabWidget *ensureTerminalWidget();
  void showTerminalPanel();
  void ensureProblemsPanel();
  void showProblemsPanel();
  void showCommandPalette();
  void showGoToLineDialog();
  void showGoToSymbolDialog();
  void showFileQuickOpen();
  void setupCommandPalette();
  void setupGoToLineDialog();
  void setupGoToSymbolDialog();
  void setupFileQuickOpen();
  void showRecentFilesDialog();
  void setupRecentFilesDialog();
  void setupNavigationMenus();
  void populateRecentMenu(QMenu *menu);
  void rememberClosedTab(const QString &filePath);
  void reopenClosedTab();
  bool isOpenInTab(const QString &filePath) const;
  void setupBreadcrumb();
  void updateBreadcrumb(const QString &filePath);
  void toggleShowWhitespace();
  void toggleShowIndentGuides();
  void navigateBack();
  void navigateForward();
  void followHistory(const NavigationLocation &location);
  NavigationLocation currentNavigationLocation();
  void recordNavigationLocation(
      int lineThreshold = NavigationHistory::kSignificantLines);
  void setupNavigationHistory();
  void setupSymbolNavigation();
  void handleDefinitionResults(const QList<DefinitionTarget> &targets);
  void jumpToTarget(const DefinitionTarget &target);
  void setupAutoSave();
  void setupDiagnostics();
  void setupNotificationManager();
  void updateLspStatusLabel(const QString &languageId, const QString &status);
  void openPythonEnvironmentDialog();
  void openLanguageServerStatusDialog();
  void retryLanguageServerForCurrentFile(const QString &languageId);
  void notifyDiagnosticsFileOpened(const QString &filePath);
  void notifyDiagnosticsFileChanged(const QString &filePath, TextArea *editor);
  void notifyDiagnosticsFileSaved(const QString &filePath,
                                  TextArea *editor = nullptr);
  void notifyDiagnosticsFileClosed(const QString &filePath);
  void flushPendingDiagnosticsChange(const QString &filePath);
  void clearPendingDiagnosticsChange(const QString &filePath);
  void onDiagnosticsChanged(const QString &uri);
  void setupGitIntegration();
  void updateGitIntegrationForPath(const QString &path);
  void applyGitIntegrationToAllPages();
  void ensureFileTreeModel();
  void ensureProjectWorkspaceVisible();
  void trackTreeExpandedState(const QModelIndex &index, bool expanded);
  void trackTreeCurrentIndex(const QModelIndex &index);
  void applyTreeStateToView(QTreeView *treeView);
  void applyTreeCurrentIndexToView(QTreeView *treeView);
  void applyTreeExpandedStateToViews();
  void setTreeCurrentPath(const QString &path);
  void loadTreeStateFromSettings(const QString &rootPath);
  void persistTreeStateToSettings();
  void restoreSessionUiState();
  // The panels that are not behind a tab, and the way their size goes.
  QHash<QDockWidget *, Qt::Orientation> frontPanels() const;
  void restorePanelSizes();
  QList<LightpadTreeView *> allTreeViews() const;
  void expandIndexInView(QTreeView *treeView, const QModelIndex &index);
  void ensureSourceControlPanel();
  void ensureConflictCenterPanel();
  void showConflictCenter();

  void addPreviewDock(QDockWidget *dock);
  void revealRightDock(QDockWidget *dock, int preferredWidth);

  bool openConflictResolver(const QString &filePath);

  bool isConflictedPath(const QString &filePath) const;

  enum class FileOpenChoice { Cancel, Preview, Whole };
  FileOpenChoice confirmLargeOrBinaryOpen(const QString &filePath);

  // Opens .csv/.tsv in the table viewer; false when the file is not handled
  // there (another extension, "edit as text", or a binary preview).
  bool openCsvViewer(LightpadTabWidget *tabWidget, const QString &filePath,
                     FileOpenChoice choice);
  void openCsvAsText(const QString &filePath);
  bool m_openCsvAsText = false;

  QHash<QString, FileOpenGuard::TextFormat> m_fileFormats;
  void ensureDebugPanel();
  void ensureTestPanel();
  void revealTestDock();

  void setupAiMenu();
  void ensureAiPanel();
  void showAiPanel();
  void updateAiStatusChip();
  void setupLocalAi();
  void showAiPreferences();
  void suggestWithAi();
  AiGhostText *ghostTextFor(TextArea *editor);
  AiPathPolicy aiPolicy() const;
  bool mayUseWithAi(const QString &path, QString *why = nullptr) const;
  void updateAiDebugState();
  void explainStopWithAi();
  void askAboutStop(const AiDebugSnapshot &snapshot);
  void repairTestWithAi(const AiTestTarget &target, const TestResult &failure);
  void attachResultToAiChat(const DbResultSet &rows);
  // One undo step; keeps the caret and the scroll position.
  static void replaceEditorText(TextArea *editor, const QString &text);

  void setupDatabaseMenu();
  void updateInspectionFonts();
  void setupBackendMenu();
  void openBackendDatabase();
  void configureBackend();
  void openBackendEnvironment(const PythonBackendProject &project);
  void runBackendCommand(const QString &title, const QString &program,
                         const QStringList &arguments,
                         const PythonBackendProject &project);
  QPointer<Terminal> m_backendTerminal;
  QPointer<Terminal> m_buildTerminal;
  QString m_backendTerminalRoot;
  // Terminal tabs owned by saved configurations, reused when they run again.
  QHash<QString, QPointer<Terminal>> m_launchTerminals;
  void ensureDatabasePanel();
  void showDatabasePanel(bool focusConsole = false);
  void toggleDatabasePanel();
  void runSqlFromEditor(bool runAll, bool explain);
  void openSqlInEditor(const QString &title, const QString &sql);
  void newSqlQuery();
  void updateDatabaseStatusChip();
  void rebuildDatabaseConnectionsMenu();
  void registerSqlCompletion();
  void trackDockLayoutChanges(QDockWidget *dock);
  void tabifyBottomDock(QDockWidget *dock);
  void polishDockTabBars();
  void syncViewToggleActionStates();
  bool isCurrentMinimapVisible() const;
  void ensureStatusLabels();
  void updatePythonEnvironmentLabel();
  void updateSourceControlDockTitle(const QString &repoRoot, bool isRepo);
  void updateProblemsStatusLabel(int errors, int warnings, int infos);
  void refreshProblemsStatusForCurrentFile();
  void restyleStatusBarItems();
  void restyleTestStatusLabel();
  void updateVimStatusLabel(const QString &text);
  void showVimStatusMessage(const QString &message);
  void setMainWindowTitle(QString title);
  void closeCurrentTab();
  void setupTabWidget();
  void setupTabWidgetConnections(LightpadTabWidget *tabWidget);
  void updateTabWidgetContext(LightpadTabWidget *tabWidget, int index);
  void applyTabWidgetTheme(LightpadTabWidget *tabWidget);
  void refreshEditorActions();
  void setupTextArea();
  void connectVimMode(TextArea *textArea);
  void disconnectVimMode();
  void showVimCommandPanel(const QString &prefix, const QString &buffer);
  void hideVimCommandPanel();
  void setupCompletionSystem();
  void noScriptAssignedWarning();
  void runTestsForCurrentContext();
  void rebuildTestTargetMenu();
  void refreshTestTargetButton();
  QString selectedTestConfigurationId() const;

  // Launching (mainwindow_launch.cpp). Run and Debug share one target: the
  // current file or a saved configuration/compound from launch.json.
  struct TerminalLaunch {
    QString title;
    QString program;
    QStringList arguments;
    QString workingDirectory;
    QMap<QString, QString> environment;
    // Shell command lines run before (must succeed) and after the program.
    QString before;
    QString after;
  };
  struct DebugLaunchRequest {
    QString title;
    DebugConfiguration configuration;
    QList<LaunchBuildStep> buildSteps;
    bool cmakeBuild = false;
    QString cmakeSourceFile;
    QString cmakeBinaryDir;
  };

  LaunchTarget activeLaunchTarget() const;
  void setActiveLaunchTarget(const LaunchTarget &target);
  void launchActiveTarget(LaunchMode mode);
  void launchTarget(const LaunchTarget &target, LaunchMode mode);
  void refreshLaunchButtons();
  void populateLaunchMenu(QMenu *menu);
  void addCMakeTargetActions(QMenu *menu, const QString &filePath);
  void addRunTemplateActions(QMenu *menu, const QString &filePath);
  void openLaunchConfigurations(const QString &filePath,
                                const LaunchTarget &selection);
  void addLaunchConfigurationFromTemplate(const QString &templateId);
  void showLaunchProblem(const QString &title, const QString &text,
                         const QString &details, const LaunchTarget &configure,
                         const QString &configureFile);
  bool prepareLaunchWorkspace(const QString &filePath);
  Terminal *launchTerminal(const QString &title,
                           const QString &workingDirectory, bool dedicated);
  // Taking a busy terminal over would kill what it is doing.
  bool isTerminalBusy(Terminal *terminal) const;
  void startTerminalLaunch(Terminal *terminal, const TerminalLaunch &launch);
  void stopFollowingLaunches();
  void detachWorkspaceRuns();
  QList<QPointer<Terminal>> m_detachedRuns;

  RunTarget resolveRunTargetForFile(const QString &filePath);
  void invalidateRunTargetCache();

  void runPath(const QString &filePath);
  void executeRunTarget(const RunTarget &target);
  void runStructuredTestTarget(const RunTarget &target);
  void runConfiguration(const QString &name);
  void launchCompound(const QString &name, LaunchMode mode);
  void setPreferredCMakeTarget(const QString &targetName);

  QString effectivePreferredCMakeTarget() const;
  QString activeEditorFilePath() const;
  QString cmakeRootForSource(const QString &filePath) const;

  bool buildCMakeExecutableForSource(const QString &filePath,
                                     const QString &configuredProgram,
                                     const QString &configuredBinaryDir,
                                     QString *programPath,
                                     QString *errorMessage,
                                     QString *chosenTargetName = nullptr);

  int publishBuildDiagnostics(const QString &buildOutput,
                              const QString &workingDirectory);
  void showBuildFailure(const QString &title, const QString &text,
                        const QString &informativeText, const QString &details);
  void showDebugBuildFailure(const QString &details);
  bool
  runBuildProcessWithProgress(const QString &title, const QStringList &command,
                              const QString &workingDirectory, QString *output,
                              QString *errorMessage,
                              const QMap<QString, QString> &environment = {});
  bool debugConfiguration(const QString &name);
  bool debugRequestForConfiguration(const DebugConfiguration &config,
                                    const QString &currentFile,
                                    DebugLaunchRequest *request);
  bool prepareDebugLaunch(DebugLaunchRequest *request);
  QString startPreparedDebugSession(const DebugConfiguration &config);
  void startDebuggingForCurrentFile();
  void startDebuggingForFile(const QString &filePath);
  void startDebuggingTests(const QStringList &targets,
                           const TestConfiguration &configuration);

  void attachDebugSession(const QString &sessionId);
  void hookInferiorTerminal(DebugSession *session);
  void hookRunInTerminal(DebugSession *session);
  void registerDebugTerminal(const QString &sessionId, Terminal *terminal);
  void showDebugTerminal(const QString &sessionId);
  void clearDebugSession();
  QList<LightpadTabWidget *> allTabWidgets() const;
  void closeEvent(QCloseEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void loadSettings();
  void saveSettings();
  QString textAreaSettingsPath() const;
  void applyHighlightForFile(const QString &filePath);
  void refreshEditorGitDetails(const QString &filePath);
  QString effectiveLanguageIdForFile(const QString &filePath);
  QString detectLanguageIdForExtension(const QString &extension) const;
  QString detectLanguageIdForFile(const QString &filePath) const;
  QString displayNameForLanguage(const QString &languageId,
                                 const QString &extension) const;
  void loadHighlightOverridesForDir(const QString &dirPath);
  bool saveHighlightOverridesForDir(const QString &dirPath) const;
  QString highlightOverrideForFile(const QString &filePath);
  void setHighlightOverrideForFile(const QString &filePath,
                                   const QString &languageId);
  void ensureProjectSettings(const QString &path);
  QString resolveProjectRootForPath(const QString &path) const;
  void ensureProjectRootForPath(const QString &path);
  bool isPathWithinRoot(const QString &path, const QString &rootPath) const;

  template <typename... Args>
  void updateAllTextAreas(void (TextArea::*f)(Args... args), Args... args);
  void updateAllTextAreas(void (TextArea::*f)(const Theme &),
                          const Theme &theme);

  QMap<QString, QString> m_highlightOverrides;
  QSet<QString> m_loadedHighlightOverrideDirs;

  QString m_projectRootPath;
  bool m_restoringSession = false;
  bool m_globalSettingsLoaded = false;
  GitFileSystemModel *m_fileTreeModel = nullptr;
  QItemSelectionModel *m_fileTreeSelectionModel = nullptr;
  QSet<QString> m_treeExpandedPaths;
  int m_treeScrollValue = 0;
  bool m_treeScrollValueInitialized = false;
  bool m_treeScrollSyncing = false;
  QString m_treeFilterText;
  ProjectSearch::Options m_treeSearchOptions;
  int m_explorerWidth = 300;
  bool m_explorerVisible = true;

  struct ClosedTab {
    QString filePath;
    int line = 0;
    int column = 0;
  };
  QList<ClosedTab> m_closedTabs;
  ClosedTab m_closingTab;
  QAction *m_reopenTabAction = nullptr;
  bool m_followingHistory = false;
  // Where the last step through the history really led.
  NavigationLocation m_followedTo;
  QString m_treeCurrentPath;
  bool m_treeSelectionSyncing = false;

public:
  void setProjectRootPath(const QString &path);
  QString getProjectRootPath() const;
  GitIntegration *getGitIntegration() const;
  GitFileSystemModel *getFileTreeModel() const;
  void setTreeFilterText(const QString &text);
  QString getTreeFilterText() const;
  void setTreeSearchOptions(const ProjectSearch::Options &options);
  ProjectSearch::Options getTreeSearchOptions() const;
  void setExplorerWidth(int width);
  int getExplorerWidth() const;
  void setExplorerVisible(bool visible);
  bool isExplorerVisible() const { return m_explorerVisible; }
  // Moves the caret to a zero-based position, in the current editor or in the
  // given file. Returns null, and moves nothing, if the file did not open.
  TextArea *goToLocation(const QString &filePath, int line, int column);
  void registerTreeView(LightpadTreeView *treeView);
};

const int defaultTabWidth = 4;
const int defaultFontSize = 12;

#endif
