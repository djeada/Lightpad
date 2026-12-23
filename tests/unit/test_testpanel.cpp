#include <QAction>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrlQuery>
#include <QtTest>

#include "test_templates/autotestrunner.h"
#include "test_templates/testconfiguration.h"
#include "test_templates/testdiscovery.h"
#include "test_templates/testrunmanager.h"
#include "ui/panels/testpanel.h"

Q_DECLARE_METATYPE(TestResult)
Q_DECLARE_METATYPE(DiscoveredTest)

class TestTestPanel : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

  void testInitialCounts();
  void testInitialTreeEmpty();
  void testAutoRunScopeSurvivesARestart();
  void testSelectedGoTestsRunInTheirPackages();
  void testConfigurationComboRefreshesAfterTemplateLoad();
  void testCtestDiscoveryUsesBuildDirectory();
  void testCargoContextMenuRunsQualifiedName();
  void testPytestDebugUsesFullNodeIds();

  void testDiscoveryPopulatesTree();
  void testDiscoveryWithSuites();
  void testDiscoveryEmptyList();
  void testDiscoveryReplacesPrevious();

  void testOnRunStartedClearsState();
  void testOnRunFinishedUpdatesCounts();
  void testOnTestFinishedAddsItem();
  void testCountsChangedSignal();

  void testFilterAllShowsEverything();
  void testFilterFailedHidesPassed();

  void testAutoRunToggle();
  void testAutoRunModeCombo();

  void testSetDiscoveryAdapter();

  void testSearchEditExists();

  void testApplyThemeUpdatesStylesheet();
  void testRunDetailsCollapsedByDefault();
  void testClickingTestExpandsDetailsPane();
  void testProgressBarHiddenInitially();
  void testProgressBarVisibleDuringRun();
  void testEmptyStateLabelVisibleInitially();
  void testEmptyStateHiddenAfterDiscovery();
  void testSearchFilterByName();
  void testEmptyActionDiscoversTests();
  void testNoMatchesCanClearFiltersWithoutLosingTests();
  void testSuiteSearchRespectsStatusFilter();
  void testCompactPanelKeepsEmptyStateVisible();
  void testDirectoryRunShowsRunDetailsAndUsesWorkspaceRoot();
  void testDirectoryRunScopesGoogleTestsToSelectedSubdir();

  void testDoubleClickEmitsLocationClicked();
  void testDoubleClickPreservesDiscoveryFilePath();
  void testDoubleClickPytestPreservesFilePath();
  void testDoubleClickCtestIdMatchesFallback();
  void testDoubleClickCtestUsesWorkspaceSourceFallback();
  void testDoubleClickOnDetailChildNavigatesToParent();
  void testDoubleClickNameFallback();

  void testSuiteItemCollapsedByDefault();
  void testTestItemFoldedByDefault();
  void testTestItemHasDetailChildrenOnFailure();
  void testDetailChildrenClearedOnRerun();

  void testStatusLabelShowsRunningDuringRun();
  void testStatusLabelShowsLatestStdoutLine();
  void testStatusLabelTruncatesLongStdoutLine();
  void testStatusLabelIgnoresStderrLines();
  void testStatusLabelClearedOnNewRun();
  void testPytestSingleClickAndEnterOpenExactDefinition();
  void testPytestSelectedRunPreservesOtherResults();
  void testTestDetailsKeepCapturedOutputAndSourceLinks();
  void testReadableColumnsAndNumericTimingSort();
  void testWorkspaceChangeClearsOldTests();
  void testDiscoveryCanBeCancelled();
  void testNativeLanguageWorkflows_data();
  void testNativeLanguageWorkflows();

private:
  QTemporaryDir m_tempDir;
  QTreeWidget *findTree(TestPanel &panel);
  QLabel *findStatusLabel(TestPanel &panel);
  QComboBox *findFilterCombo(TestPanel &panel);
  QComboBox *findConfigCombo(TestPanel &panel);
  TestRunManager *findRunManager(TestPanel &panel);
  QLineEdit *findSearchEdit(TestPanel &panel);
  QProgressBar *findProgressBar(TestPanel &panel);
  QLabel *findEmptyStateLabel(TestPanel &panel);
  QTextEdit *findDetailPane(TestPanel &panel);
  QToolButton *findDetailToggle(TestPanel &panel);
};

void TestTestPanel::initTestCase() {
  qRegisterMetaType<TestResult>("TestResult");
  qRegisterMetaType<DiscoveredTest>("DiscoveredTest");
  qRegisterMetaType<QList<DiscoveredTest>>("QList<DiscoveredTest>");
  QVERIFY(m_tempDir.isValid());
}

void TestTestPanel::cleanupTestCase() {}

QTreeWidget *TestTestPanel::findTree(TestPanel &panel) {
  return panel.findChild<QTreeWidget *>("testTree");
}

QLabel *TestTestPanel::findStatusLabel(TestPanel &panel) {
  return panel.findChild<QLabel *>("statusLabel");
}

QComboBox *TestTestPanel::findFilterCombo(TestPanel &panel) {
  return panel.findChild<QComboBox *>("filterCombo");
}

QComboBox *TestTestPanel::findConfigCombo(TestPanel &panel) {
  return panel.findChild<QComboBox *>("configCombo");
}

TestRunManager *TestTestPanel::findRunManager(TestPanel &panel) {
  return panel.findChild<TestRunManager *>();
}

QLineEdit *TestTestPanel::findSearchEdit(TestPanel &panel) {
  return panel.findChild<QLineEdit *>("testSearchEdit");
}

QProgressBar *TestTestPanel::findProgressBar(TestPanel &panel) {
  return panel.findChild<QProgressBar *>("testProgressBar");
}

QLabel *TestTestPanel::findEmptyStateLabel(TestPanel &panel) {
  return panel.findChild<QLabel *>("testEmptyState");
}

QTextEdit *TestTestPanel::findDetailPane(TestPanel &panel) {
  return panel.findChild<QTextEdit *>("testDetailPane");
}

QToolButton *TestTestPanel::findDetailToggle(TestPanel &panel) {
  return panel.findChild<QToolButton *>("testDetailToggle");
}

void TestTestPanel::testInitialCounts() {
  TestPanel panel;
  QCOMPARE(panel.passedCount(), 0);
  QCOMPARE(panel.failedCount(), 0);
  QCOMPARE(panel.skippedCount(), 0);
  QCOMPARE(panel.erroredCount(), 0);
}

void TestTestPanel::testInitialTreeEmpty() {
  TestPanel panel;
  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 0);
}

void TestTestPanel::testConfigurationComboRefreshesAfterTemplateLoad() {
  TestPanel panel;
  QComboBox *configCombo = findConfigCombo(panel);
  QVERIFY(configCombo != nullptr);
  QCOMPARE(configCombo->count(), 0);

  QVERIFY(TestConfigurationManager::instance().loadTemplates());
  QVERIFY(configCombo->count() > 0);
}

void TestTestPanel::testCtestDiscoveryUsesBuildDirectory() {
  TestPanel panel;
  QVERIFY(TestConfigurationManager::instance().loadTemplates());

  QComboBox *configCombo = findConfigCombo(panel);
  QVERIFY(configCombo != nullptr);
  const int gtestIndex = configCombo->findData("gtest_cmake");
  QVERIFY(gtestIndex >= 0);
  configCombo->setCurrentIndex(gtestIndex);

  class CapturingDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString lastPath;

    QString adapterId() const override { return "ctest"; }
    void discover(const QString &path) override {
      lastPath = path;
      emit discoveryFinished({});
    }
    void cancel() override {}
  };

  CapturingDiscoveryAdapter adapter;
  panel.setDiscoveryAdapter(&adapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  panel.discoverTests();

  QCOMPARE(adapter.lastPath, QDir(m_tempDir.path()).absoluteFilePath("build"));
}

void TestTestPanel::testCargoContextMenuRunsQualifiedName() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  TestPanel panel;
  panel.setWorkspaceFolder(project.path());
  TestConfiguration config;
  config.id = "cargo_exact_test";
  config.name = "Cargo exact test";
  config.command = "/bin/true";
  config.outputFormat = "cargo";
  config.runSingleTest.args = {"${testName}"};
  TestConfigurationManager::instance().addConfiguration(config);
  auto *combo = findConfigCombo(panel);
  QVERIFY(combo != nullptr);
  const int index = combo->findData(config.id);
  QVERIFY(index >= 0);
  combo->setCurrentIndex(index);

  class CargoDiscovery : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "cargo"; }
    void discover(const QString &) override {
      DiscoveredTest test;
      test.id = "tests::nested::addition";
      test.name = "addition";
      emit discoveryFinished({test});
    }
    void cancel() override {}
  } adapter;
  panel.setDiscoveryAdapter(&adapter);
  adapter.discover(project.path());
  panel.show();
  QCoreApplication::processEvents();
  auto *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 1);
  const QPoint point = tree->visualItemRect(tree->topLevelItem(0)).center();
  QSignalSpy started(findRunManager(panel), &TestRunManager::processStarted);
  QSignalSpy finished(findRunManager(panel), &TestRunManager::runFinished);
  bool triggered = false;
  QTimer::singleShot(0, &panel, [&]() {
    auto *menu = panel.findChild<QMenu *>();
    if (!menu)
      return;
    for (auto *action : menu->actions()) {
      if (action->text() == "Run This Test") {
        action->trigger();
        triggered = true;
        break;
      }
    }
    menu->close();
  });
  QVERIFY(
      QMetaObject::invokeMethod(&panel, "onContextMenu", Q_ARG(QPoint, point)));
  QVERIFY(triggered);
  QTRY_COMPARE(started.size(), 1);
  QCOMPARE(started.first().at(1).toStringList(),
           QStringList{"tests::nested::addition"});
  QTRY_COMPARE(finished.size(), 1);
  TestConfigurationManager::instance().removeConfiguration(config.id);
}

void TestTestPanel::testPytestDebugUsesFullNodeIds() {
  QTemporaryDir project;
  TestPanel panel;
  TestConfigurationManager::instance().loadTemplates();
  panel.setWorkspaceFolder(project.path());
  auto *combo = findConfigCombo(panel);
  const int index = combo->findData("pytest");
  QVERIFY(index >= 0);
  combo->setCurrentIndex(index);
  class Discovery : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "pytest"; }
    void discover(const QString &) override {
      emit discoveryFinished(
          {{"test_post[author role]", "TestEndpoints",
            "tests/test_api.py::TestEndpoints::test_post[author role]",
            "tests/test_api.py", 8}});
    }
    void cancel() override {}
  } adapter;
  panel.setDiscoveryAdapter(&adapter);
  adapter.discover(project.path());
  auto *tree = findTree(panel);
  auto *suite = tree->topLevelItem(0);
  QVERIFY(suite != nullptr);
  auto *item = suite->child(0);
  QVERIFY(item != nullptr);
  item->setSelected(true);
  QSignalSpy debug(&panel, &TestPanel::debugTestsRequested);
  panel.debugSelectedTests();
  QCOMPARE(debug.count(), 1);
  QCOMPARE(
      debug.first().first().toStringList(),
      QStringList{"tests/test_api.py::TestEndpoints::test_post[author role]"});
  tree->clearSelection();
  suite->setSelected(true);
  panel.debugSelectedTests();
  QCOMPARE(debug.count(), 2);
  QCOMPARE(debug.last().first().toStringList(),
           debug.first().first().toStringList());
  panel.debugAllTests();
  QVERIFY(debug.last().first().toStringList().isEmpty());
  panel.debugTestFile("tests/test_api.py");
  QCOMPARE(debug.last().first().toStringList(),
           QStringList{"tests/test_api.py"});
}

void TestTestPanel::testDiscoveryPopulatesTree() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest t1;
      t1.name = "test_alpha";
      t1.id = "test_alpha";
      t1.suite = "";
      tests.append(t1);

      DiscoveredTest t2;
      t2.name = "test_beta";
      t2.id = "test_beta";
      t2.suite = "";
      tests.append(t2);

      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());

  mockAdapter.discover(m_tempDir.path());

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 2);
  QCOMPARE(tree->topLevelItem(0)->text(0), "test_alpha");
  QCOMPARE(tree->topLevelItem(1)->text(0), "test_beta");
}

void TestTestPanel::testDiscoveryWithSuites() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest t1;
      t1.name = "test_one";
      t1.id = "suite::test_one";
      t1.suite = "MySuite";
      t1.filePath = "/path/test.py";
      t1.line = 10;
      tests.append(t1);

      DiscoveredTest t2;
      t2.name = "test_two";
      t2.id = "suite::test_two";
      t2.suite = "MySuite";
      tests.append(t2);

      DiscoveredTest t3;
      t3.name = "standalone";
      t3.id = "standalone";
      t3.suite = "";
      tests.append(t3);

      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());

  mockAdapter.discover(m_tempDir.path());

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);

  QCOMPARE(tree->topLevelItemCount(), 2);

  QTreeWidgetItem *suiteItem = nullptr;
  QTreeWidgetItem *standaloneItem = nullptr;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    if (tree->topLevelItem(i)->text(0) == "MySuite")
      suiteItem = tree->topLevelItem(i);
    else if (tree->topLevelItem(i)->text(0) == "standalone")
      standaloneItem = tree->topLevelItem(i);
  }

  QVERIFY(suiteItem != nullptr);
  QVERIFY(standaloneItem != nullptr);
  QCOMPARE(suiteItem->childCount(), 2);
  QCOMPARE(suiteItem->child(0)->text(0), "test_one");
  QCOMPARE(suiteItem->child(1)->text(0), "test_two");
}

void TestTestPanel::testDiscoveryEmptyList() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      emit discoveryFinished(QList<DiscoveredTest>());
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());

  mockAdapter.discover(m_tempDir.path());

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 0);
}

void TestTestPanel::testDiscoveryReplacesPrevious() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QList<DiscoveredTest> batch;
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override { emit discoveryFinished(batch); }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());

  DiscoveredTest t1;
  t1.name = "old_test";
  t1.id = "old_test";
  mockAdapter.batch = {t1};
  mockAdapter.discover(m_tempDir.path());

  QTreeWidget *tree = findTree(panel);
  QCOMPARE(tree->topLevelItemCount(), 1);

  DiscoveredTest t2;
  t2.name = "new_test_a";
  t2.id = "new_test_a";
  DiscoveredTest t3;
  t3.name = "new_test_b";
  t3.id = "new_test_b";
  mockAdapter.batch = {t2, t3};
  mockAdapter.discover(m_tempDir.path());

  QCOMPARE(tree->topLevelItemCount(), 2);
  QCOMPARE(tree->topLevelItem(0)->text(0), "new_test_a");
}

void TestTestPanel::testOnRunStartedClearsState() {
  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  QCOMPARE(panel.passedCount(), 0);
  QCOMPARE(panel.failedCount(), 0);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 0);
}

void TestTestPanel::testOnRunFinishedUpdatesCounts() {
  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runFinished(5, 2, 1, 0);

  QCOMPARE(panel.passedCount(), 5);
  QCOMPARE(panel.failedCount(), 2);
  QCOMPARE(panel.skippedCount(), 1);
  QCOMPARE(panel.erroredCount(), 0);
}

void TestTestPanel::testOnTestFinishedAddsItem() {
  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test1";
  result.name = "test_example";
  result.suite = "";
  result.status = TestStatus::Passed;
  result.durationMs = 42;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 1);
  QCOMPARE(tree->topLevelItem(0)->text(0), "test_example");
  QCOMPARE(tree->topLevelItem(0)->text(1), "Passed");
}

void TestTestPanel::testCountsChangedSignal() {
  TestPanel panel;
  QSignalSpy countsSpy(&panel, &TestPanel::countsChanged);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runFinished(3, 1, 0, 1);

  QCOMPARE(countsSpy.count(), 1);
  QList<QVariant> args = countsSpy.at(0);
  QCOMPARE(args.at(0).toInt(), 3);
  QCOMPARE(args.at(1).toInt(), 1);
  QCOMPARE(args.at(2).toInt(), 0);
  QCOMPARE(args.at(3).toInt(), 1);
}

void TestTestPanel::testFilterAllShowsEverything() {
  TestPanel panel;
  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult r1;
  r1.id = "pass1";
  r1.name = "pass_test";
  r1.suite = "";
  r1.status = TestStatus::Passed;
  emit runMgr->testFinished(r1);

  TestResult r2;
  r2.id = "fail1";
  r2.name = "fail_test";
  r2.suite = "";
  r2.status = TestStatus::Failed;
  emit runMgr->testFinished(r2);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);

  QComboBox *filter = findFilterCombo(panel);
  QVERIFY(filter != nullptr);
  filter->setCurrentIndex(0);

  QCOMPARE(tree->topLevelItem(0)->isHidden(), false);
  QCOMPARE(tree->topLevelItem(1)->isHidden(), false);
}

void TestTestPanel::testFilterFailedHidesPassed() {
  TestPanel panel;
  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult r1;
  r1.id = "pass1";
  r1.name = "pass_test";
  r1.suite = "";
  r1.status = TestStatus::Passed;
  emit runMgr->testFinished(r1);

  TestResult r2;
  r2.id = "fail1";
  r2.name = "fail_test";
  r2.suite = "";
  r2.status = TestStatus::Failed;
  emit runMgr->testFinished(r2);

  QComboBox *filter = findFilterCombo(panel);
  QVERIFY(filter != nullptr);
  filter->setCurrentIndex(1);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);

  QCOMPARE(tree->topLevelItem(0)->isHidden(), true);
  QCOMPARE(tree->topLevelItem(1)->isHidden(), false);
}

void TestTestPanel::testAutoRunToggle() {
  TestPanel panel;
  AutoTestRunner *autoRunner = panel.autoTestRunner();
  QVERIFY(autoRunner != nullptr);

  QCOMPARE(autoRunner->isEnabled(), false);

  QAction *autoRunAction = panel.findChild<QAction *>("autoRunAction");
  QVERIFY(autoRunAction != nullptr);

  autoRunAction->setChecked(true);
  QCOMPARE(autoRunner->isEnabled(), true);

  autoRunAction->setChecked(false);
  QCOMPARE(autoRunner->isEnabled(), false);
}

void TestTestPanel::testAutoRunModeCombo() {
  TestPanel panel;
  AutoTestRunner *autoRunner = panel.autoTestRunner();
  QVERIFY(autoRunner != nullptr);

  QComboBox *modeCombo = panel.findChild<QComboBox *>("autoRunModeCombo");
  QVERIFY(modeCombo != nullptr);

  QAction *autoRunAction = panel.findChild<QAction *>("autoRunAction");
  QVERIFY(autoRunAction != nullptr);
  autoRunAction->setChecked(true);

  modeCombo->setCurrentIndex(1);
  QCOMPARE(autoRunner->mode(), AutoRunMode::CurrentFileOnSave);

  modeCombo->setCurrentIndex(2);
  QCOMPARE(autoRunner->mode(), AutoRunMode::LastSelection);
}

void TestTestPanel::testSetDiscoveryAdapter() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    bool discoverCalled = false;
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      discoverCalled = true;
      emit discoveryFinished(QList<DiscoveredTest>());
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());

  panel.discoverTests();
  QVERIFY(mockAdapter.discoverCalled);
}

void TestTestPanel::testSearchEditExists() {
  TestPanel panel;
  QLineEdit *searchEdit = findSearchEdit(panel);
  QVERIFY(searchEdit != nullptr);
  QVERIFY(searchEdit->placeholderText().contains("Search"));
}

void TestTestPanel::testApplyThemeUpdatesStylesheet() {
  TestPanel panel;
  panel.setObjectName("testPanel");

  Theme firstTheme;
  firstTheme.backgroundColor = QColor("#101820");
  firstTheme.surfaceColor = QColor("#17232d");
  firstTheme.foregroundColor = QColor("#f2f5f7");
  firstTheme.borderColor = QColor("#2d3c48");
  firstTheme.accentColor = QColor("#61dafb");
  firstTheme.accentSoftColor = QColor("#23435b");
  firstTheme.successColor = QColor("#3ddc97");
  firstTheme.errorColor = QColor("#ff5f56");

  Theme secondTheme = firstTheme;
  secondTheme.backgroundColor = QColor("#2b1b12");
  secondTheme.surfaceColor = QColor("#3a2418");
  secondTheme.foregroundColor = QColor("#f7eadf");
  secondTheme.borderColor = QColor("#6b4a38");
  secondTheme.accentColor = QColor("#ffb454");
  secondTheme.accentSoftColor = QColor("#6a4522");

  panel.applyTheme(firstTheme);
  const QString firstStyleSheet = panel.styleSheet();

  panel.applyTheme(secondTheme);
  const QString secondStyleSheet = panel.styleSheet();

  QVERIFY(firstStyleSheet.contains("QWidget#testPanel"));
  QVERIFY(firstStyleSheet.contains(firstTheme.backgroundColor.name()));
  QVERIFY(firstStyleSheet.contains(firstTheme.accentColor.name()));
  QVERIFY(secondStyleSheet.contains(secondTheme.backgroundColor.name()));
  QVERIFY(secondStyleSheet.contains(secondTheme.accentColor.name()));
  QVERIFY(!secondStyleSheet.contains(firstTheme.accentColor.name()));
}

void TestTestPanel::testRunDetailsCollapsedByDefault() {
  TestPanel panel;
  panel.show();

  QToolButton *detailToggle = findDetailToggle(panel);
  QTextEdit *detailPane = findDetailPane(panel);
  QVERIFY(detailToggle != nullptr);
  QVERIFY(detailPane != nullptr);
  QCOMPARE(detailToggle->isChecked(), false);
  QVERIFY(!detailPane->isVisible());
}

void TestTestPanel::testClickingTestExpandsDetailsPane() {
  TestPanel panel;
  panel.show();

  QToolButton *detailToggle = findDetailToggle(panel);
  QTextEdit *detailPane = findDetailPane(panel);
  QVERIFY(detailToggle != nullptr);
  QVERIFY(detailPane != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  emit runMgr->runStarted();

  TestResult result;
  result.id = "details";
  result.name = "test_details";
  result.status = TestStatus::Failed;
  result.message = "Expected 1 but got 2";
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemClicked(item, 0);

  QCOMPARE(detailToggle->isChecked(), true);
  QCOMPARE(detailPane->isHidden(), false);
  QVERIFY(detailPane->toPlainText().contains("Expected 1 but got 2"));
}

void TestTestPanel::testProgressBarHiddenInitially() {
  TestPanel panel;
  panel.show();
  QProgressBar *progressBar = findProgressBar(panel);
  QVERIFY(progressBar != nullptr);
  QCOMPARE(progressBar->isVisible(), false);
}

void TestTestPanel::testProgressBarVisibleDuringRun() {
  TestPanel panel;
  panel.show();
  QProgressBar *progressBar = findProgressBar(panel);
  QVERIFY(progressBar != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();
  QCOMPARE(progressBar->isVisible(), true);

  emit runMgr->runFinished(1, 0, 0, 0);
  QCOMPARE(progressBar->isVisible(), false);
}

void TestTestPanel::testEmptyStateLabelVisibleInitially() {
  TestPanel panel;
  panel.show();
  QLabel *emptyState = findEmptyStateLabel(panel);
  QVERIFY(emptyState != nullptr);
  QCOMPARE(emptyState->isVisible(), true);
}

void TestTestPanel::testEmptyStateHiddenAfterDiscovery() {
  TestPanel panel;

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest t1;
      t1.name = "test_one";
      t1.id = "test_one";
      t1.suite = "";
      tests.append(t1);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  QLabel *emptyState = findEmptyStateLabel(panel);
  QVERIFY(emptyState != nullptr);
  QCOMPARE(emptyState->isVisible(), false);
}

void TestTestPanel::testSearchFilterByName() {
  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult r1;
  r1.id = "alpha";
  r1.name = "test_alpha";
  r1.suite = "";
  r1.status = TestStatus::Passed;
  emit runMgr->testFinished(r1);

  TestResult r2;
  r2.id = "beta";
  r2.name = "test_beta";
  r2.suite = "";
  r2.status = TestStatus::Passed;
  emit runMgr->testFinished(r2);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 2);

  QLineEdit *searchEdit = findSearchEdit(panel);
  QVERIFY(searchEdit != nullptr);
  searchEdit->setText("alpha");

  QCOMPARE(tree->topLevelItem(0)->isHidden(), false);
  QCOMPARE(tree->topLevelItem(1)->isHidden(), true);

  searchEdit->setText("");
  QCOMPARE(tree->topLevelItem(0)->isHidden(), false);
  QCOMPARE(tree->topLevelItem(1)->isHidden(), false);
}

void TestTestPanel::testDirectoryRunShowsRunDetailsAndUsesWorkspaceRoot() {
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());

  const QString testsDir = QDir(m_tempDir.path()).absoluteFilePath("tests");
  QDir().mkpath(testsDir);
  QFile sourceFile(QDir(testsDir).absoluteFilePath("sample_test.cpp"));
  QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
  sourceFile.write("int sample_test() { return 0; }\n");
  sourceFile.close();

  TestConfiguration config;
  config.id = "panel_echo_directory_run";
  config.name = "Panel Echo Directory Run";
  config.language = "C++";
  config.extensions = {"cpp"};
  config.command = "/bin/echo";
  config.args = {"workspace=${workspaceFolder}", "target=${file}"};
  config.workingDirectory = "${workspaceFolder}";
  config.outputFormat = "tap";

  auto &manager = TestConfigurationManager::instance();
  manager.addConfiguration(config);

  QComboBox *configCombo = findConfigCombo(panel);
  QVERIFY(configCombo != nullptr);
  const int configIndex = configCombo->findData(config.id);
  QVERIFY(configIndex >= 0);
  configCombo->setCurrentIndex(configIndex);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  QSignalSpy processSpy(runMgr, &TestRunManager::processStarted);

  panel.runTestsForPath(testsDir);

  QVERIFY(processSpy.count() > 0 || processSpy.wait(1000));
  QCOMPARE(processSpy.count(), 1);
  QCOMPARE(processSpy.at(0).at(0).toString(), QString("/bin/echo"));
  QCOMPARE(processSpy.at(0).at(2).toString(), m_tempDir.path());

  QTextEdit *detailPane = panel.findChild<QTextEdit *>("testRunOutput");
  QVERIFY(detailPane != nullptr);
  QTRY_VERIFY(detailPane->toPlainText().contains(
      "Result: No tests were reported for this run."));
  const QString detailText = detailPane->toPlainText();
  QVERIFY(detailText.contains("Scope: Directory"));
  QVERIFY(detailText.contains("Target: " + testsDir));
  QVERIFY(detailText.contains("Workspace: " + m_tempDir.path()));
  QVERIFY(detailText.contains("Working directory: " + m_tempDir.path()));
  QVERIFY(detailText.contains("Command: /bin/echo"));
  QVERIFY(detailText.contains("workspace=" + m_tempDir.path()));
  QVERIFY(detailText.contains("target=" + testsDir));
  QVERIFY(detailText.contains("Result: No tests were reported for this run."));

  QLabel *emptyState = findEmptyStateLabel(panel);
  QVERIFY(emptyState != nullptr);
  QVERIFY(emptyState->text().contains("No tests were reported"));

  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);
  QTRY_VERIFY(statusLabel->text().contains("No tests were reported"));

  manager.removeConfiguration(config.id);
}

void TestTestPanel::testDirectoryRunScopesGoogleTestsToSelectedSubdir() {
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());

  const QString dbDir = QDir(m_tempDir.path()).absoluteFilePath("tests/db");
  const QString renderDir =
      QDir(m_tempDir.path()).absoluteFilePath("tests/render");
  QDir().mkpath(dbDir);
  QDir().mkpath(renderDir);

  QFile dbFile(QDir(dbDir).absoluteFilePath("frame_profile_test.cpp"));
  QVERIFY(dbFile.open(QIODevice::WriteOnly | QIODevice::Text));
  dbFile.write("#include <gtest/gtest.h>\n"
               "TEST(FrameProfileTest, ResetZeroes) {}\n"
               "TEST(FrameProfileTest, DisabledProfileIgnoresWrites) {}\n"
               "TEST_P(ParamTest, Works) {}\n"
               "TYPED_TEST(TypedTest, Holds) {}\n");
  dbFile.close();

  QFile renderFile(QDir(renderDir).absoluteFilePath("render_profile_test.cpp"));
  QVERIFY(renderFile.open(QIODevice::WriteOnly | QIODevice::Text));
  renderFile.write("#include <gtest/gtest.h>\n"
                   "TEST(RenderProfileTest, DrawsOverlay) {}\n");
  renderFile.close();

  const QString outputPath = m_tempDir.filePath("scoped-pattern.txt");
  const QString scriptPath = m_tempDir.filePath("capture_pattern.sh");
  QFile scriptFile(scriptPath);
  QVERIFY(scriptFile.open(QIODevice::WriteOnly | QIODevice::Text));
  scriptFile.write("#!/bin/sh\nprintf '%s' \"$1\" > \"$2\"\n");
  scriptFile.close();
  scriptFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                            QFileDevice::ExeOwner);

  TestConfiguration config;
  config.id = "panel_scoped_gtest";
  config.name = "Panel Scoped GTest";
  config.language = "C++";
  config.extensions = {"cpp"};
  config.command = "/bin/sh";
  config.args = {"-c", "exit 99"};
  config.runFailed.args = {scriptPath, "${testName}", outputPath};
  config.outputFormat = "ctest";

  auto &manager = TestConfigurationManager::instance();
  manager.addConfiguration(config);

  QComboBox *configCombo = findConfigCombo(panel);
  QVERIFY(configCombo != nullptr);
  const int configIndex = configCombo->findData(config.id);
  QVERIFY(configIndex >= 0);
  configCombo->setCurrentIndex(configIndex);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  QSignalSpy processSpy(runMgr, &TestRunManager::processStarted);

  panel.runTestsForPath(dbDir);

  QVERIFY(processSpy.count() > 0 || processSpy.wait(1000));
  QCOMPARE(processSpy.count(), 1);

  QTRY_VERIFY(QFileInfo::exists(outputPath));
  QFile outputFile(outputPath);
  QVERIFY(outputFile.open(QIODevice::ReadOnly));
  const QString pattern = QString::fromUtf8(outputFile.readAll());
  QVERIFY(pattern.contains("FrameProfileTest\\.ResetZeroes"));
  QVERIFY(pattern.contains("FrameProfileTest\\.DisabledProfileIgnoresWrites"));
  QVERIFY(!pattern.contains("RenderProfileTest\\.DrawsOverlay"));
  // Names as CTest lists them after the tests were instantiated.
  const QRegularExpression names(pattern);
  for (const char *name :
       {"FrameProfileTest.ResetZeroes", "Small/ParamTest.Works/0",
        "TypedTest/1.Holds", "TypedTest.Holds<int>"})
    QVERIFY2(names.match(name).hasMatch(), name);
  QVERIFY(!names.match("OtherParamTest.Works").hasMatch());

  manager.removeConfiguration(config.id);
}

void TestTestPanel::testDoubleClickEmitsLocationClicked() {
  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  const QString sourcePath =
      QDir(m_tempDir.path()).absoluteFilePath("src/test_example.cpp");
  QDir().mkpath(QFileInfo(sourcePath).absolutePath());
  QFile sourceFile(sourcePath);
  QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
  sourceFile.write("int main() { return 0; }\n");
  sourceFile.close();

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test1";
  result.name = "test_example";
  result.suite = "";
  result.status = TestStatus::Passed;
  result.filePath = sourcePath;
  result.line = 42;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), sourcePath);
  QCOMPARE(spy.at(0).at(1).toInt(), 42);
}

void TestTestPanel::testDoubleClickPreservesDiscoveryFilePath() {
  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  class MockDiscoveryAdapter : public ITestDiscoveryAdapter {
  public:
    QString sourcePath;

    QString adapterId() const override { return "mock"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest dt;
      dt.name = "test_example";
      dt.id = "test1";
      dt.suite = "";
      dt.filePath = sourcePath;
      dt.line = 10;
      tests.append(dt);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockDiscoveryAdapter mockAdapter;
  mockAdapter.sourcePath =
      QDir(m_tempDir.path()).absoluteFilePath("tests/discovered_test.cpp");
  QDir().mkpath(QFileInfo(mockAdapter.sourcePath).absolutePath());
  QFile discoveredFile(mockAdapter.sourcePath);
  QVERIFY(discoveredFile.open(QIODevice::WriteOnly | QIODevice::Text));
  discoveredFile.write("void discovered_test() {}\n");
  discoveredFile.close();
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test1";
  result.name = "test_example";
  result.suite = "";
  result.status = TestStatus::Passed;

  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), mockAdapter.sourcePath);
  QCOMPARE(spy.at(0).at(1).toInt(), 10);
}

void TestTestPanel::testDoubleClickPytestPreservesFilePath() {

  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  class MockPytestDiscovery : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock_pytest"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest dt;
      dt.name = "test_add";
      dt.suite = "TestArithmetic";
      dt.filePath = "tests/test_math.py";
      dt.id = "tests/test_math.py::TestArithmetic::test_add";
      tests.append(dt);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockPytestDiscovery mockAdapter;
  const QString pytestPath =
      QDir(m_tempDir.path()).absoluteFilePath("tests/test_math.py");
  QDir().mkpath(QFileInfo(pytestPath).absolutePath());
  QFile pytestFile(pytestPath);
  QVERIFY(pytestFile.open(QIODevice::WriteOnly | QIODevice::Text));
  pytestFile.write("def test_add():\n    assert 1 + 1 == 2\n");
  pytestFile.close();
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  emit runMgr->runStarted();

  TestResult result;
  result.id = "tests/test_math.py::TestArithmetic::test_add";
  result.name = "TestArithmetic::test_add";
  result.suite = "tests/test_math.py";
  result.filePath = "tests/test_math.py";
  result.status = TestStatus::Passed;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);

  QVERIFY(tree->topLevelItemCount() > 0);
  QTreeWidgetItem *suiteItem = tree->topLevelItem(0);
  QVERIFY(suiteItem != nullptr);
  QVERIFY(suiteItem->childCount() > 0);
  QTreeWidgetItem *item = suiteItem->child(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), pytestPath);
}

void TestTestPanel::testDoubleClickCtestIdMatchesFallback() {

  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  class MockCtestDiscovery : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock_ctest"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest dt;
      dt.name = "LoggerTests";
      dt.id = "1";
      dt.filePath = "/project/build";
      tests.append(dt);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockCtestDiscovery mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  emit runMgr->runStarted();

  TestResult result;
  result.id = "1";
  result.name = "LoggerTests";
  result.status = TestStatus::Passed;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 0);
}

void TestTestPanel::testDoubleClickCtestUsesWorkspaceSourceFallback() {
  TestPanel panel;
  QVERIFY(TestConfigurationManager::instance().loadTemplates());

  QComboBox *configCombo = findConfigCombo(panel);
  QVERIFY(configCombo != nullptr);
  const int gtestIndex = configCombo->findData("gtest_cmake");
  QVERIFY(gtestIndex >= 0);
  configCombo->setCurrentIndex(gtestIndex);

  const QString sourcePath =
      QDir(m_tempDir.path()).absoluteFilePath("tests/test_serialization.cpp");
  QDir().mkpath(QFileInfo(sourcePath).absolutePath());
  QFile sourceFile(sourcePath);
  QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
  sourceFile.write("#include <gtest/gtest.h>\n"
                   "\n"
                   "TEST(SerializationTest, EntitySerializationBasic) {\n"
                   "  SUCCEED();\n"
                   "}\n");
  sourceFile.close();

  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  class MockCtestDiscovery : public ITestDiscoveryAdapter {
  public:
    QString adapterId() const override { return "mock_ctest"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest dt;
      dt.name = "SerializationTest.EntitySerializationBasic";
      dt.id = "1";
      dt.filePath = "/project/build/tests";
      tests.append(dt);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockCtestDiscovery mockAdapter;
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  emit runMgr->runStarted();

  TestResult result;
  result.id = "1";
  result.name = "SerializationTest.EntitySerializationBasic";
  result.status = TestStatus::Passed;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), sourcePath);
  QCOMPARE(spy.at(0).at(1).toInt(), 3);
}

void TestTestPanel::testDoubleClickOnDetailChildNavigatesToParent() {

  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  const QString sourcePath =
      QDir(m_tempDir.path()).absoluteFilePath("src/test_fail.cpp");
  QDir().mkpath(QFileInfo(sourcePath).absolutePath());
  QFile sourceFile(sourcePath);
  QVERIFY(sourceFile.open(QIODevice::WriteOnly | QIODevice::Text));
  sourceFile.write("void test_fail() {}\n");
  sourceFile.close();

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test_fail";
  result.name = "test_fail";
  result.suite = "";
  result.status = TestStatus::Failed;
  result.filePath = sourcePath;
  result.line = 10;
  result.message = "Expected 1 but got 2";
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *testItem = tree->topLevelItem(0);
  QVERIFY(testItem != nullptr);

  QVERIFY(testItem->childCount() > 0);
  QTreeWidgetItem *detailChild = testItem->child(0);
  QVERIFY(detailChild != nullptr);

  emit tree->itemDoubleClicked(detailChild, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), sourcePath);
  QCOMPARE(spy.at(0).at(1).toInt(), 10);
}

void TestTestPanel::testDoubleClickNameFallback() {

  TestPanel panel;
  QSignalSpy spy(&panel, &TestPanel::locationClicked);

  class MockNameDiscovery : public ITestDiscoveryAdapter {
  public:
    QString sourcePath;

    QString adapterId() const override { return "mock_name"; }
    void discover(const QString &) override {
      QList<DiscoveredTest> tests;
      DiscoveredTest dt;
      dt.name = "test_example";
      dt.id = "discovered.test_example";
      dt.suite = "";
      dt.filePath = sourcePath;
      dt.line = 5;
      tests.append(dt);
      emit discoveryFinished(tests);
    }
    void cancel() override {}
  };

  MockNameDiscovery mockAdapter;
  mockAdapter.sourcePath =
      QDir(m_tempDir.path()).absoluteFilePath("src/discovered_test.cpp");
  QDir().mkpath(QFileInfo(mockAdapter.sourcePath).absolutePath());
  QFile nameFallbackFile(mockAdapter.sourcePath);
  QVERIFY(nameFallbackFile.open(QIODevice::WriteOnly | QIODevice::Text));
  nameFallbackFile.write("void test_example() {}\n");
  nameFallbackFile.close();
  panel.setDiscoveryAdapter(&mockAdapter);
  panel.setWorkspaceFolder(m_tempDir.path());
  mockAdapter.discover(m_tempDir.path());

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);
  emit runMgr->runStarted();

  TestResult result;
  result.id = "runner.test_example";
  result.name = "test_example";
  result.suite = "";
  result.status = TestStatus::Passed;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  emit tree->itemDoubleClicked(item, 0);

  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toString(), mockAdapter.sourcePath);
  QCOMPARE(spy.at(0).at(1).toInt(), 5);
}

void TestTestPanel::testSuiteItemCollapsedByDefault() {

  TestPanel panel;
  panel.show();

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult result;
  result.id = "MySuite::test_one";
  result.name = "test_one";
  result.suite = "MySuite";
  result.status = TestStatus::Passed;
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QCOMPARE(tree->topLevelItemCount(), 1);

  QTreeWidgetItem *suiteItem = tree->topLevelItem(0);
  QVERIFY(suiteItem != nullptr);
  QCOMPARE(suiteItem->text(0), QString("MySuite"));

  QCOMPARE(suiteItem->isExpanded(), true);
}

void TestTestPanel::testTestItemFoldedByDefault() {

  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test_fail";
  result.name = "test_fail";
  result.suite = "";
  result.status = TestStatus::Failed;
  result.message = "Expected 1 but got 2";
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  QVERIFY(item->childCount() > 0);
  QCOMPARE(item->isExpanded(), false);
}

void TestTestPanel::testTestItemHasDetailChildrenOnFailure() {

  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult result;
  result.id = "test_fail";
  result.name = "test_fail";
  result.suite = "";
  result.status = TestStatus::Failed;
  result.message = "Expected 1 but got 2";
  result.stackTrace = "at test_fail() line 10";
  result.stdoutOutput = "some output line";
  result.stderrOutput = "some error line";
  emit runMgr->testFinished(result);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  QCOMPARE(item->childCount(), 4);

  QStringList childTexts;
  for (int i = 0; i < item->childCount(); ++i)
    childTexts << item->child(i)->text(0);

  QVERIFY(childTexts.at(0).contains("Message:"));
  QVERIFY(childTexts.at(1).contains("Stack Trace:"));
  QVERIFY(childTexts.at(2).contains("stdout:"));
  QVERIFY(childTexts.at(3).contains("stderr:"));

  emit runMgr->runStarted();

  QCOMPARE(tree->topLevelItemCount(), 1);
  QCOMPARE(tree->topLevelItem(0), item);
  QCOMPARE(item->childCount(), 0);
  QCOMPARE(item->text(1), QString("Queued"));

  TestResult passedResult;
  passedResult.id = "test_pass";
  passedResult.name = "test_pass";
  passedResult.suite = "";
  passedResult.status = TestStatus::Passed;
  emit runMgr->testFinished(passedResult);

  QCOMPARE(tree->topLevelItemCount(), 2);
  QTreeWidgetItem *passedItem = tree->topLevelItem(1);
  QVERIFY(passedItem != nullptr);
  QCOMPARE(passedItem->childCount(), 0);
}

void TestTestPanel::testDetailChildrenClearedOnRerun() {

  TestPanel panel;

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  TestResult firstRun;
  firstRun.id = "test1";
  firstRun.name = "test_example";
  firstRun.suite = "";
  firstRun.status = TestStatus::Failed;
  firstRun.message = "first failure message";
  emit runMgr->testFinished(firstRun);

  QTreeWidget *tree = findTree(panel);
  QVERIFY(tree != nullptr);
  QTreeWidgetItem *item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);
  QCOMPARE(item->childCount(), 1);
  QVERIFY(item->child(0)->text(0).contains("first failure message"));

  emit runMgr->runStarted();

  QCOMPARE(tree->topLevelItemCount(), 1);
  QCOMPARE(tree->topLevelItem(0), item);
  QCOMPARE(item->childCount(), 0);
  QCOMPARE(item->text(1), QString("Queued"));

  TestResult secondRun;
  secondRun.id = "test1";
  secondRun.name = "test_example";
  secondRun.suite = "";
  secondRun.status = TestStatus::Failed;
  secondRun.message = "second failure message";
  emit runMgr->testFinished(secondRun);

  item = tree->topLevelItem(0);
  QVERIFY(item != nullptr);

  QCOMPARE(item->childCount(), 1);
  QVERIFY(item->child(0)->text(0).contains("second failure message"));
}

void TestTestPanel::testStatusLabelShowsRunningDuringRun() {
  TestPanel panel;
  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  QVERIFY(statusLabel->text().contains("Running tests"));
}

void TestTestPanel::testStatusLabelShowsLatestStdoutLine() {
  TestPanel panel;
  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();
  emit runMgr->outputLine("Building project...", false);

  QVERIFY(statusLabel->text().contains("Building project..."));
  QVERIFY(statusLabel->text().contains("Running tests"));
}

void TestTestPanel::testStatusLabelTruncatesLongStdoutLine() {
  TestPanel panel;
  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  const QString longLine = QString("x").repeated(200);
  emit runMgr->outputLine(longLine, false);

  const QString labelText = statusLabel->text();

  QVERIFY(!labelText.contains(longLine));

  QVERIFY(labelText.contains(QChar(0x2026)));
}

void TestTestPanel::testStatusLabelIgnoresStderrLines() {
  TestPanel panel;
  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();

  emit runMgr->outputLine("some error text", true);

  const QString labelText = statusLabel->text();
  QVERIFY(!labelText.contains("some error text"));
}

void TestTestPanel::testStatusLabelClearedOnNewRun() {
  TestPanel panel;
  QLabel *statusLabel = findStatusLabel(panel);
  QVERIFY(statusLabel != nullptr);

  TestRunManager *runMgr = findRunManager(panel);
  QVERIFY(runMgr != nullptr);

  emit runMgr->runStarted();
  emit runMgr->outputLine("first run output", false);
  QVERIFY(statusLabel->text().contains("first run output"));

  emit runMgr->runStarted();
  QVERIFY(!statusLabel->text().contains("first run output"));
  QVERIFY(statusLabel->text().contains("Running tests"));
}

void TestTestPanel::testEmptyActionDiscoversTests() {
  class Adapter : public ITestDiscoveryAdapter {
  public:
    int calls = 0;
    QString adapterId() const override { return "fixture"; }
    void discover(const QString &) override {
      ++calls;
      DiscoveredTest test;
      test.id = test.name = "discovered_test";
      emit discoveryFinished({test});
    }
    void cancel() override {}
  } adapter;
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());
  panel.setDiscoveryAdapter(&adapter);
  panel.resize(760, 220);
  panel.show();
  auto *action = panel.findChild<QPushButton *>("testEmptyAction");
  QVERIFY(action);
  QVERIFY(action->isVisible());
  QTest::mouseClick(action, Qt::LeftButton);
  QCOMPARE(adapter.calls, 1);
  QCOMPARE(findTree(panel)->topLevelItemCount(), 1);
  QVERIFY(findEmptyStateLabel(panel)->isHidden());
}

void TestTestPanel::testNoMatchesCanClearFiltersWithoutLosingTests() {
  TestPanel panel;
  panel.show();
  auto *manager = findRunManager(panel);
  TestResult result;
  result.id = "test.alpha";
  result.name = "alpha";
  result.status = TestStatus::Passed;
  emit manager->testFinished(result);
  findSearchEdit(panel)->setText("missing");
  auto *empty = findEmptyStateLabel(panel);
  QVERIFY(empty->isVisible());
  QVERIFY(empty->text().contains("No tests match"));
  auto *action = panel.findChild<QPushButton *>("testEmptyAction");
  QVERIFY(action->isVisible());
  QTest::mouseClick(action, Qt::LeftButton);
  QVERIFY(findSearchEdit(panel)->text().isEmpty());
  QVERIFY(!findTree(panel)->topLevelItem(0)->isHidden());
  QCOMPARE(findTree(panel)->topLevelItemCount(), 1);
  QVERIFY(empty->isHidden());
}

void TestTestPanel::testSuiteSearchRespectsStatusFilter() {
  TestPanel panel;
  auto *manager = findRunManager(panel);
  TestResult passed;
  passed.id = "suite.passed";
  passed.name = "passed";
  passed.suite = "Recovery";
  passed.status = TestStatus::Passed;
  TestResult failed = passed;
  failed.id = "suite.failed";
  failed.name = "failed";
  failed.status = TestStatus::Failed;
  emit manager->testFinished(passed);
  emit manager->testFinished(failed);
  findFilterCombo(panel)->setCurrentIndex(1);
  findSearchEdit(panel)->setText("Recovery");
  auto *suite = findTree(panel)->topLevelItem(0);
  QVERIFY(!suite->isHidden());
  QCOMPARE(suite->childCount(), 2);
  QVERIFY(suite->child(0)->isHidden());
  QVERIFY(!suite->child(1)->isHidden());
}

void TestTestPanel::testCompactPanelKeepsEmptyStateVisible() {
  TestPanel panel;
  panel.resize(760, 220);
  panel.show();
  QTest::qWait(20);
  QCOMPARE(panel.size(), QSize(760, 220));
  auto *empty = findEmptyStateLabel(panel);
  QVERIFY(empty->isVisible());
  QVERIFY(empty->height() >= empty->fontMetrics().height());
  QVERIFY(panel.rect().contains(empty->mapTo(&panel, empty->rect().center())));
  QVERIFY(!findDetailPane(panel)->isVisible());
  QVERIFY(panel.findChild<QWidget *>("testDetailSection")->isHidden());
}

void TestTestPanel::testPytestSingleClickAndEnterOpenExactDefinition() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  QDir(project.path()).mkpath("tests");
  const QString path = project.filePath("tests/test_routes.py");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("class TestOther:\n"
             "    def test_endpoint(self):\n"
             "        pass\n\n"
             "class TestAPI:\n"
             "    @decorator\n"
             "    async def test_endpoint(self):\n"
             "        pass\n");
  file.close();
  TestPanel panel;
  panel.setWorkspaceFolder(project.path());
  panel.resize(1000, 650);
  panel.show();
  TestResult result;
  result.id = "tests/test_routes.py::TestAPI::test_endpoint[author role]";
  result.name = "TestAPI::test_endpoint[author role]";
  result.filePath = "tests/test_routes.py";
  result.status = TestStatus::Passed;
  // This runner has no source-line metadata and no preceding discovery.
  emit findRunManager(panel)->testFinished(result);
  auto *tree = findTree(panel);
  tree->expandAll();
  auto *item = tree->topLevelItem(0)->child(0);
  QSignalSpy navigated(&panel, &TestPanel::locationClicked);
  QTest::qWait(20);
  QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                    tree->visualItemRect(item).center());
  QVERIFY(!navigated.isEmpty());
  QCOMPARE(navigated.last().at(0).toString(), path);
  QCOMPARE(navigated.last().at(1).toInt(), 7);
  tree->setFocus();
  QTest::keyClick(tree, Qt::Key_Return);
  QCOMPARE(navigated.size(), 2);
  QCOMPARE(navigated.last().at(1).toInt(), 7);
  auto *browser = panel.findChild<QTextBrowser *>("testDetailPane");
  QVERIFY(browser->toPlainText().contains("test_routes.py:7"));
}

void TestTestPanel::testPytestSelectedRunPreservesOtherResults() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  const QString path = project.filePath("test_routes.py");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("def test_endpoint(): pass\ndef test_other(): pass\n");
  file.close();
  const QString script = project.filePath("runner.sh");
  QFile run(script);
  QVERIFY(run.open(QIODevice::WriteOnly));
  run.write(
      "echo "
      "'@@LIGHTPAD_PYTEST@@{\"event\":\"finished\",\"id\":\"test_routes.py::"
      "test_endpoint\","
      "\"name\":\"test_endpoint\",\"status\":\"passed\",\"durationMs\":4}'\n");
  run.close();
  TestPanel panel;
  panel.setWorkspaceFolder(project.path());
  TestConfiguration config;
  config.id = "panel_selected_pytest";
  config.name = config.id;
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "pytest";
  auto &configs = TestConfigurationManager::instance();
  configs.addConfiguration(config);
  findConfigCombo(panel)->setCurrentIndex(
      findConfigCombo(panel)->findData(config.id));
  auto *runner = findRunManager(panel);
  TestResult first;
  first.id = "test_routes.py::test_endpoint";
  first.name = "test_endpoint";
  first.filePath = path;
  first.line = 1;
  first.status = TestStatus::Failed;
  first.message = "old failure";
  emit runner->testFinished(first);
  TestResult other = first;
  other.id = "test_routes.py::test_other";
  other.name = "test_other";
  other.line = 2;
  other.status = TestStatus::Passed;
  other.message.clear();
  emit runner->testFinished(other);
  auto *tree = findTree(panel);
  auto *group = tree->topLevelItem(0);
  auto *selected = group->child(0);
  tree->setCurrentItem(selected);
  QSignalSpy process(runner, &TestRunManager::processStarted);
  QSignalSpy finished(runner, &TestRunManager::runFinished);
  panel.runSelectedTests();
  QCOMPARE(process.size(), 1);
  QVERIFY(
      process.first().at(1).toStringList().contains(path + "::test_endpoint"));
  QCOMPARE(group->childCount(), 2);
  QCOMPARE(selected->text(1), QString("Queued"));
  QCOMPARE(selected->childCount(), 0);
  QCOMPARE(group->child(1)->text(1), QString("Passed"));
  QTRY_COMPARE(finished.size(), 1);
  QCOMPARE(panel.passedCount(), 1);
  QCOMPARE(tree->currentItem(), selected);
  QVERIFY(selected->isSelected());
  QCOMPARE(group->childCount(), 2);
  QCOMPARE(selected->text(1), QString("Passed"));
  QCOMPARE(group->child(1)->text(1), QString("Passed"));
  configs.removeConfiguration(config.id);
}

void TestTestPanel::testTestDetailsKeepCapturedOutputAndSourceLinks() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  const QString path = project.filePath("test_routes.py");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("def test_endpoint():\n    assert False\n");
  file.close();
  TestPanel panel;
  panel.setWorkspaceFolder(project.path());
  TestResult result;
  result.id = "test_routes.py::test_endpoint";
  result.name = "test_endpoint";
  result.filePath = path;
  result.line = 1;
  result.status = TestStatus::Failed;
  result.stackTrace = "test_routes.py:2: AssertionError";
  result.stdoutOutput = "response body: <html>failed</html>";
  result.stderrOutput = "database stderr";
  auto *runner = findRunManager(panel);
  emit runner->testFinished(result);
  auto *tree = findTree(panel);
  auto *item = tree->topLevelItem(0)->child(0);
  emit tree->itemClicked(item, 0);
  auto *browser = panel.findChild<QTextBrowser *>("testDetailPane");
  QVERIFY(browser->toPlainText().contains(result.stdoutOutput));
  QVERIFY(browser->toPlainText().contains(result.stderrOutput));
  QVERIFY(browser->toHtml().contains("lightpad-source://failure"));
  QVERIFY(
      !browser->toHtml().contains("<html>failed</html>")); // Output is escaped.
  QSignalSpy navigated(&panel, &TestPanel::locationClicked);
  QUrl link("lightpad-source://failure");
  QUrlQuery query;
  query.addQueryItem("file", path);
  query.addQueryItem("line", "2");
  link.setQuery(query);
  emit browser->anchorClicked(link);
  QCOMPARE(navigated.size(), 1);
  QCOMPARE(navigated.first().at(1).toInt(), 2);
  emit runner->outputLine("unrelated run output", false);
  QTest::qWait(120);
  QVERIFY(browser->toPlainText().contains(result.stdoutOutput));
  QVERIFY(!browser->toPlainText().contains("unrelated run output"));
}

void TestTestPanel::testReadableColumnsAndNumericTimingSort() {
  TestPanel panel;
  panel.resize(1200, 700);
  panel.applyTheme(Theme());
  panel.setContentFont(QFont("Monospace", 24));
  panel.show();
  auto *tree = findTree(panel);
  QVERIFY(tree->isColumnHidden(2));
  TestResult result;
  result.id = "slow";
  result.name = "test_endpoint_with_a_very_long_name_and_many_conditions_that_"
                "must_remain_readable";
  result.status = TestStatus::Passed;
  result.durationMs = 12000;
  // Manual widths must not prevent the first reported duration from appearing.
  tree->setColumnWidth(0, 500);
  auto *runner = findRunManager(panel);
  emit runner->testFinished(result);
  result.id = "fast";
  result.name = "test_fast";
  result.durationMs = 900;
  emit runner->testFinished(result);
  QTest::qWait(20);
  QCOMPARE(tree->font().pointSize(), 24);
  QCOMPARE(tree->header()->font().pointSize(), 24);
  QVERIFY(!tree->isColumnHidden(2));
  QVERIFY(tree->visualItemRect(tree->topLevelItem(0)).height() >
          tree->fontMetrics().height() * 2);
  tree->sortItems(2, Qt::AscendingOrder);
  QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole).toString(),
           QString("fast"));
  tree->sortItems(2, Qt::DescendingOrder);
  QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole).toString(),
           QString("slow"));
}

void TestTestPanel::testWorkspaceChangeClearsOldTests() {
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());
  TestResult result;
  result.id = "old";
  result.name = "old";
  result.status = TestStatus::Failed;
  emit findRunManager(panel)->testFinished(result);
  QCOMPARE(findTree(panel)->topLevelItemCount(), 1);
  QTemporaryDir nextProject;
  QVERIFY(nextProject.isValid());
  panel.setWorkspaceFolder(nextProject.path());
  QCOMPARE(findTree(panel)->topLevelItemCount(), 0);
  QCOMPARE(panel.failedCount(), 0);
  QVERIFY(findDetailPane(panel)->toPlainText().isEmpty());
}

void TestTestPanel::testDiscoveryCanBeCancelled() {
  class SlowDiscovery : public ITestDiscoveryAdapter {
  public:
    bool cancelled = false;
    QString adapterId() const override { return "pytest"; }
    void discover(const QString &) override {}
    void cancel() override { cancelled = true; }
  } discovery;
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());
  panel.setDiscoveryAdapter(&discovery);
  panel.discoverTests();
  QVERIFY(!findConfigCombo(panel)->isEnabled());
  QVERIFY(!panel.findChild<QAction *>("runSelectedTestsAction")->isEnabled());
  panel.stopTests();
  QVERIFY(discovery.cancelled);
  QVERIFY(findConfigCombo(panel)->isEnabled());
  QVERIFY(findProgressBar(panel)->isHidden());
  QCOMPARE(findStatusLabel(panel)->text(), QString("Discovery cancelled"));
}

void TestTestPanel::testNativeLanguageWorkflows_data() {
  QTest::addColumn<QString>("language");
  QTest::addColumn<QString>("configurationId");
  QTest::addColumn<int>("passed");
  QTest::addColumn<QString>("failureText");
  QTest::newRow("C++-GoogleTest-CTest")
      << QString("cpp") << QString("gtest_cmake") << 1
      << QString("C++ response payload");
  QTest::newRow("C-CTest") << QString("c") << QString("ctest_c") << 1
                           << QString("Assertion failed");
  QTest::newRow("Rust-Cargo") << QString("rust") << QString("cargo_test") << 2
                              << QString("Rust failure payload");
  QTest::newRow("Node.js-Jest")
      << QString("node") << QString("jest") << 1 << QString("Expected");
}

void TestTestPanel::testNativeLanguageWorkflows() {
  if (!qEnvironmentVariableIsSet("LIGHTPAD_TEST_UI_LANGUAGES"))
    QSKIP("Set LIGHTPAD_TEST_UI_LANGUAGES=1 for real C/C++/Rust/Node.js UI "
          "checks.");
  QFETCH(QString, language);
  QFETCH(QString, configurationId);
  QFETCH(int, passed);
  QFETCH(QString, failureText);
  QTemporaryDir project;
  QVERIFY(project.isValid());
  const QString fixture =
      QStringLiteral(LIGHTPAD_TEST_UI_FIXTURES) + '/' + language;
  QDirIterator files(fixture, QDir::Files, QDirIterator::Subdirectories);
  while (files.hasNext()) {
    const QString source = files.next();
    const QString target =
        project.filePath(QDir(fixture).relativeFilePath(source));
    QDir().mkpath(QFileInfo(target).absolutePath());
    QVERIFY(QFile::copy(source, target));
  }
  auto runTool = [&](const QString &program, const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(project.path());
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, args);
    if (!process.waitForFinished(30000) || process.exitCode() != 0) {
      qWarning().noquote() << process.errorString() << process.readAll();
      return false;
    }
    return true;
  };
  if (language == "cpp" || language == "c") {
    QStringList arguments{"-S", project.path(), "-B",
                          project.filePath("build")};
    const QString gtest = qEnvironmentVariable("LIGHTPAD_TEST_GTEST_SOURCE");
    if (language == "cpp" && !gtest.isEmpty())
      arguments << "-DLIGHTPAD_GTEST_SOURCE_DIR=" + gtest;
    QVERIFY(runTool("cmake", arguments));
    QVERIFY(runTool("cmake", {"--build", project.filePath("build"), "-j4"}));
  } else if (language == "node") {
    const QString modules =
        qEnvironmentVariable("LIGHTPAD_TEST_JEST_NODE_MODULES");
    QVERIFY2(!modules.isEmpty(), "Set LIGHTPAD_TEST_JEST_NODE_MODULES to a "
                                 "node_modules directory containing Jest.");
    QVERIFY(QFile::link(modules, project.filePath("node_modules")));
  }
  TestPanel panel;
  QVERIFY(TestConfigurationManager::instance().loadTemplates());
  panel.setWorkspaceFolder(project.path());
  auto *config = findConfigCombo(panel);
  const int index = config->findData(configurationId);
  QVERIFY(index >= 0);
  config->setCurrentIndex(index);
  panel.applyTheme(Theme());
  panel.setContentFont(QFont("Monospace", 17));
  panel.resize(1400, 850);
  panel.show();
  panel.discoverTests();
  QTRY_VERIFY_WITH_TIMEOUT(
      findStatusLabel(panel)->text().startsWith("Discovered") ||
          findStatusLabel(panel)->text().startsWith("Discovery error"),
      30000);
  QVERIFY2(!findStatusLabel(panel)->text().startsWith("Discovery error"),
           qPrintable(findStatusLabel(panel)->text()));
  auto *tree = findTree(panel);
  auto leaves = [&]() {
    QList<QTreeWidgetItem *> result;
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
      if (!(*it)->data(0, Qt::UserRole + 3).toBool() &&
          !(*it)->data(0, Qt::UserRole + 4).toBool())
        result << *it;
    return result;
  };
  const int total = passed + 2;
  QCOMPARE(leaves().size(), total);
  QSignalSpy navigated(&panel, &TestPanel::locationClicked);
  auto *discovered = leaves().first();
  for (QTreeWidgetItemIterator it(tree); *it; ++it)
    if ((*it)->data(0, Qt::UserRole + 3).toBool())
      (*it)->setExpanded(true);
  emit tree->itemClicked(discovered, 0);
  QVERIFY(!navigated.isEmpty());
  QVERIFY(QFileInfo(navigated.last().first().toString()).isFile());
  QVERIFY(navigated.last().at(1).toInt() > 0);
  auto *runner = findRunManager(panel);
  QSignalSpy finished(runner, &TestRunManager::runFinished);
  panel.runAll();
  QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
  QCOMPARE(panel.passedCount(), passed);
  QCOMPARE(panel.failedCount(), 1);
  QCOMPARE(panel.skippedCount(), 1);
  QCOMPARE(panel.erroredCount(), 0);
  QCOMPARE(leaves().size(),
           total); // Discovery and results must reuse the same rows.
  QVERIFY(leaves().contains(discovered));
  QTreeWidgetItem *pass = nullptr, *failure = nullptr;
  for (auto *item : leaves()) {
    if (item->text(1) == "Passed")
      pass = item;
    if (item->text(1) == "Failed")
      failure = item;
  }
  QVERIFY(pass && failure);
  tree->clearSelection();
  tree->setCurrentItem(failure);
  emit tree->itemClicked(failure, 0);
  QVERIFY(findDetailPane(panel)->toPlainText().contains(failureText));
  const QString definition = navigated.last().first().toString();
  QVERIFY2(!definition.endsWith("CMakeLists.txt") &&
               !definition.endsWith(".cmake"),
           qPrintable(definition));
  QVERIFY(navigated.last().at(1).toInt() > 0);
  panel.setContentFont(QFont("Monospace", 24));
  QTest::qWait(50);
  QCOMPARE(tree->font().pointSize(), 24);
  QCOMPARE(tree->header()->font().pointSize(), 24);
  panel.grab().save("/tmp/lightpad-tests-ui-" + language + "-24pt.png");
  tree->clearSelection();
  pass->setSelected(true);
  failure->setSelected(true);
  panel.runSelectedTests();
  QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 30000);
  QCOMPARE(panel.passedCount(), 1);
  QCOMPARE(panel.failedCount(), 1);
  QCOMPARE(panel.skippedCount(), 0);
  QCOMPARE(leaves().size(), total);
  panel.runFailed();
  QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 30000);
  QCOMPARE(panel.passedCount(), 0);
  QCOMPARE(panel.failedCount(), 1);
  QCOMPARE(leaves().size(), total);
}

void TestTestPanel::testAutoRunScopeSurvivesARestart() {
  QTemporaryDir first, second;
  {
    TestPanel panel;
    panel.setWorkspaceFolder(first.path());
    panel.findChild<QAction *>("autoRunAction")->setChecked(true);
    panel.findChild<QComboBox *>("autoRunModeCombo")->setCurrentIndex(1);
  }
  TestPanel panel;
  auto *action = panel.findChild<QAction *>("autoRunAction");
  auto *mode = panel.findChild<QComboBox *>("autoRunModeCombo");
  panel.setWorkspaceFolder(first.path());
  QVERIFY(action->isChecked() && mode->isEnabled());
  QCOMPARE(mode->currentIndex(), 1);
  // It is a choice for one project, and nothing is written into another.
  panel.setWorkspaceFolder(second.path());
  QVERIFY(!action->isChecked() && !mode->isEnabled());
  QVERIFY(!QFile::exists(second.filePath(".lightpad/autotest.json")));
  panel.setWorkspaceFolder(first.path());
  QVERIFY(action->isChecked());
  QCOMPARE(mode->currentIndex(), 1);
}

void TestTestPanel::testSelectedGoTestsRunInTheirPackages() {
  TestPanel panel;
  panel.setWorkspaceFolder(m_tempDir.path());
  TestConfiguration config;
  config.id = "panel_go";
  config.name = "Panel Go";
  config.command = "/bin/echo";
  config.args = {"test", "-json", "./..."};
  config.outputFormat = "go_json";
  auto &manager = TestConfigurationManager::instance();
  manager.addConfiguration(config);
  QComboBox *combo = findConfigCombo(panel);
  combo->setCurrentIndex(combo->findData(config.id));
  auto *runner = findRunManager(panel);
  for (const char *package : {"ex/a", "ex/b"}) {
    TestResult result;
    result.id = QString(package) + "/TestFoo";
    result.name = "TestFoo";
    result.suite = package;
    result.status = TestStatus::Passed;
    emit runner->testFinished(result);
  }
  auto *tree = panel.findChild<QTreeWidget *>();
  QCOMPARE(tree->topLevelItemCount(), 2);
  tree->topLevelItem(0)->child(0)->setSelected(true);
  tree->topLevelItem(1)->child(0)->setSelected(true);
  QSignalSpy started(runner, &TestRunManager::processStarted);
  panel.runSelectedTests();
  QCOMPARE(started.count(), 1);
  QCOMPARE(
      started.first().at(1).toStringList(),
      (QStringList{"test", "-json", "-run", "^(TestFoo)$", "ex/a", "ex/b"}));
  manager.removeConfiguration(config.id);
}

QTEST_MAIN(TestTestPanel)
#include "test_testpanel.moc"
