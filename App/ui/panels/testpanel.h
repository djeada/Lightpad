#ifndef TESTPANEL_H
#define TESTPANEL_H

#include "../../ai/aitestrunner.h"
#include "../../settings/theme.h"
#include "../../test_templates/autotestrunner.h"
#include "../../test_templates/testconfiguration.h"
#include "../../test_templates/testdiscovery.h"
#include "../../test_templates/testrunmanager.h"
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

class TestPanel : public QWidget {
  Q_OBJECT

public:
  explicit TestPanel(QWidget *parent = nullptr);
  ~TestPanel();

  void applyTheme(const Theme &theme);
  void setContentFont(const QFont &font);
  void setWorkspaceFolder(const QString &folder);

  void setDiscoveryAdapter(ITestDiscoveryAdapter *adapter);

  int passedCount() const { return m_passedCount; }
  int failedCount() const { return m_failedCount; }
  int skippedCount() const { return m_skippedCount; }
  int erroredCount() const { return m_erroredCount; }

  AutoTestRunner *autoTestRunner() const { return m_autoTestRunner; }

  void saveState() const;
  void restoreState();

  void notifyFileSaved(const QString &filePath);

signals:
  // Asks the AI assistant about a failed test.
  void repairRequested(const AiTestTarget &target, const TestResult &failure);
  void locationClicked(const QString &filePath, int line, int column);
  void countsChanged(int passed, int failed, int skipped, int errored);
  void debugTestsRequested(const QStringList &targets,
                           const TestConfiguration &configuration);

public slots:
  void runAll();
  void runSelectedTests();
  void openSelectedTest();
  void runFailed();
  void runCurrentFile(const QString &filePath);
  void runTestsForPath(const QString &path);
  bool runWithConfigurationId(const QString &configId,
                              const QString &filePath = QString());
  void stopTests();
  void discoverTests();
  void debugAllTests();
  void debugSelectedTests();
  void debugTestFile(const QString &filePath);
  void openConfigurationDialog();

protected:
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
  void onTestStarted(const TestResult &result);
  void onTestFinished(const TestResult &result);
  void onRunStarted();
  void onRunFinished(int passed, int failed, int skipped, int errored);
  void onOutputLine(const QString &line, bool isError);
  void onProcessStarted(const QString &command, const QStringList &args,
                        const QString &workingDirectory);
  void onProcessFinished(int exitCode, bool normalExit);
  void onItemDoubleClicked(QTreeWidgetItem *item, int column);
  void onItemClicked(QTreeWidgetItem *item, int column);
  void onFilterChanged(int index);
  void onConfigChanged(int index);
  void onContextMenu(const QPoint &pos);
  void onDiscoveryFinished(const QList<DiscoveredTest> &tests);
  void onDiscoveryError(const QString &message);
  void onAutoRunModeChanged(int index);
  void onAutoRunToggled(bool checked);
  void showAutoRunState();
  void onSearchTextChanged(const QString &text);

private:
  void setupUI();
  void setupToolbar();
  QStringList pytestTargets(QTreeWidgetItem *item) const;
  void runItems(const QList<QTreeWidgetItem *> &selection,
                const QString &scope);
  QTreeWidgetItem *updateTestItem(const TestResult &result);
  void updateSuiteSummaries();
  void updateSelectionActions();
  void showItemDetails(QTreeWidgetItem *item);
  void fitTestColumns();
  void openSourceLink(const QUrl &url);
  void updateStatusLabel();
  void updateRunningStatusLabel();
  void updateTreeItemIcon(QTreeWidgetItem *item, TestStatus status);
  QTreeWidgetItem *findOrCreateSuiteItem(const QString &suite);
  QTreeWidgetItem *findTestItem(const QString &id);
  void applyFilter();
  void applySearchFilter();
  void refreshConfigurations();
  void syncAutoRunConfiguration();
  TestConfiguration currentConfiguration() const;
  // How to run just this test again.
  AiTestTarget targetFor(QTreeWidgetItem *item) const;
  QString discoveryRootForConfiguration(const TestConfiguration &config) const;
  void populateTreeFromDiscovery(const QList<DiscoveredTest> &tests);
  void connectDiscoveryAdapter();
  void updateDiscoveryAdapterForConfig();
  void updateEmptyState();
  void setDetailsExpanded(bool expanded);
  bool supportsGoogleTestPathScoping(const TestConfiguration &config) const;
  bool runGoogleTestScopedPath(const TestConfiguration &config,
                               const QString &path);
  QStringList googleTestPatternsForPath(const TestConfiguration &config,
                                        const QString &path) const;
  void resetRunContext();
  void recordRunRequest(const TestConfiguration &config, const QString &scope,
                        const QString &targetPath = QString());
  void refreshRunDetails();
  QString buildRunDetailsText() const;
  const DiscoveredTest *findDiscoveredTestByName(const QString &name) const;
  bool resolveSourceLocation(QTreeWidgetItem *item, QString *filePath,
                             int *line);
  bool resolveWorkspaceSourceLocation(QTreeWidgetItem *item, QString *filePath,
                                      int *line) const;

  QWidget *m_headerShell;
  QToolBar *m_toolbar;
  QToolButton *m_optionsButton;
  QAction *m_runAllAction;
  QAction *m_runSelectedAction = nullptr;
  QAction *m_openSourceAction = nullptr;
  QAction *m_debugAction = nullptr;
  QAction *m_runFailedAction;
  QAction *m_stopAction;
  QAction *m_clearAction;
  QAction *m_discoverAction;
  QAction *m_autoRunAction;
  QAction *m_configureAction;
  QComboBox *m_filterCombo;
  QComboBox *m_configCombo;
  QComboBox *m_autoRunModeCombo;
  QLineEdit *m_searchEdit;
  QProgressBar *m_progressBar;

  QSplitter *m_splitter;
  QTreeWidget *m_tree;
  QWidget *m_detailSection;
  QToolButton *m_detailToggleButton;
  QTextEdit *m_detailPane;
  QTabWidget *m_detailTabs = nullptr;
  QTextEdit *m_runOutputPane = nullptr;
  QLabel *m_statusLabel;
  QLabel *m_emptyStateLabel;
  QWidget *m_emptyState;
  QPushButton *m_emptyAction;

  TestRunManager *m_runManager;
  AutoTestRunner *m_autoTestRunner;
  ITestDiscoveryAdapter *m_discoveryAdapter = nullptr;
  bool m_ownsDiscoveryAdapter = false;
  QString m_workspaceFolder;
  Theme m_theme;

  int m_passedCount = 0;
  int m_failedCount = 0;
  int m_skippedCount = 0;
  int m_erroredCount = 0;

  QMap<QString, QTreeWidgetItem *> m_suiteItems;
  QMap<QString, QTreeWidgetItem *> m_testItems;
  QMap<QString, TestResult> m_testResults;
  QMap<QString, DiscoveredTest> m_discoveredTests;
  QStringList m_runTargets;
  QSet<QString> m_completedRunIds;
  int m_expectedTests = 0;
  bool m_cancelled = false;
  bool m_discovering = false;
  bool m_running = false;
  bool m_fittingColumns = false;
  bool m_userSizedColumns = false;
  bool m_hasDurations = false;
  int m_runGeneration = 0;

  QString m_latestStdoutLine;
  QString m_lastRunConfigurationName;
  QString m_lastRunScope;
  QString m_lastRunTargetPath;
  QString m_lastRunCommand;
  QStringList m_lastRunArgs;
  QString m_lastRunWorkingDirectory;
  QString m_lastRunOutput;
  QTimer *m_runDetailsRefreshTimer = nullptr;
  int m_lastRunExitCode = 0;
  bool m_lastRunExitedNormally = true;
  bool m_hasRunContext = false;
  bool m_lastRunProducedResults = false;
};

#endif
