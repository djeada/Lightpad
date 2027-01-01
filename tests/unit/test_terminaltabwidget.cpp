#include "uitesthelpers.h"

#include "settings/theme.h"
#include "theme/themeengine.h"
#include "ui/dialogs/themedmessagebox.h"
#include "ui/panels/terminal.h"
#include "ui/panels/terminaltabwidget.h"
#include <QMenu>
#include <QObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QtTest/QtTest>

class TestTerminalTabWidget : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

  void testConstruction();

  void testTerminalCount();
  void testCurrentTerminal();
  void testSelectNamedTerminalAcrossPanes();
  void testFocusAndMergeAcrossPanes();
  void testCloseLastLeftTabKeepsRightSelection();
  void testProfileMenuAndInvalidProfile();
#ifndef Q_OS_WIN
  void testShellPathAndProfileStartup();
  void testWorkspaceChangePreservesBusySessions();
  void testCloseRunningTabRequiresConfirmation();
#endif

  void testAvailableShellProfiles();
  void testIsSplit();
  void testSplitHorizontalAddsPane();
  void testUnsplitKeepsTerminals();
  void testObjectNames();
  void testCloseButtonConfiguration();
  void testCloseButtonEmitsSignal();
  void testKillButtonExists();
  void testKillButtonInitialState();
  void testStopButtonIsVisibleAction();
  void testControlsLiveInTabCorner();
  void testNewTerminalButtonClickAddsTab();
  void testMultipleTerminalTabsRemainVisible();
  void testNewTerminalWhileProcessRunsKeepsOldTab();
  void testApplyThemeUpdatesTabStyles();
  void testSnapshotNotEmpty();
  void testTabsHaveVisibleCloseButtons();
};

void TestTerminalTabWidget::initTestCase() {}

void TestTerminalTabWidget::cleanupTestCase() {}

void TestTerminalTabWidget::testConstruction() {
  TerminalTabWidget *widget = new TerminalTabWidget();
  QVERIFY(widget != nullptr);

  QVERIFY(widget->terminalCount() >= 1);

  widget->closeAllTerminals();
  delete widget;
}

void TestTerminalTabWidget::testTerminalCount() {
  TerminalTabWidget widget;

  int initialCount = widget.terminalCount();
  QVERIFY(initialCount >= 1);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testCurrentTerminal() {
  TerminalTabWidget widget;

  Terminal *current = widget.currentTerminal();
  QVERIFY(current != nullptr);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testSelectNamedTerminalAcrossPanes() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget);
  Terminal *debuggee = widget.addNewTerminal(QString(), "Debuggee I/O");
  auto *tabs = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabs);
  QCOMPARE(tabs->tabText(tabs->indexOf(debuggee)), QString("Debuggee I/O"));

  widget.splitHorizontal();
  Terminal *other = widget.currentTerminal();
  QVERIFY(other != debuggee);
  QVERIFY(widget.setCurrentTerminal(debuggee));
  QCOMPARE(widget.currentTerminal(), debuggee);
  QTRY_VERIFY(debuggee->isAncestorOf(QApplication::focusWidget()));

  QVERIFY(widget.setCurrentTerminal(other));
  QCOMPARE(widget.currentTerminal(), other);
  QTRY_VERIFY(other->isAncestorOf(QApplication::focusWidget()));
  QVERIFY(!widget.setCurrentTerminal(nullptr));
  QCOMPARE(widget.currentTerminal(), other);
  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testFocusAndMergeAcrossPanes() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget, QSize(1100, 360));
  widget.applyTheme(Theme{});
  Terminal *left = widget.currentTerminal();
  widget.splitHorizontal();
  Terminal *right = widget.currentTerminal();
  QVERIFY(left != right);
  auto *split = widget.findChild<QTabWidget *>("terminalSplitTabs");
  QVERIFY(split);
  QVERIFY(!split->tabBar()->property("inactivePane").toBool());
  QTRY_VERIFY(right->isAncestorOf(QApplication::focusWidget()));

  left->setFocus();
  QTRY_COMPARE(widget.currentTerminal(), left);
  QVERIFY(split->tabBar()->property("inactivePane").toBool());
  auto *tabs = widget.findChild<QTabWidget *>("terminalTabs");
  auto *button = widget.findChild<QToolButton *>("newTerminalButton");
  QVERIFY(tabs && button);
  QTest::mouseClick(button, Qt::LeftButton);
  QCOMPARE(tabs->count(), 2);
  QCOMPARE(widget.currentTerminal(), widget.terminalAt(1));

  right->setFocus();
  QTRY_COMPARE(widget.currentTerminal(), right);
  widget.addNewTerminal();
  QVERIFY(widget.setCurrentTerminal(right));
  widget.unsplit();
  QCOMPARE(widget.currentTerminal(), right);
  QCOMPARE(widget.terminalCount(), 4);
  QTRY_VERIFY(right->isAncestorOf(QApplication::focusWidget()));
}

void TestTerminalTabWidget::testCloseLastLeftTabKeepsRightSelection() {
  TerminalTabWidget widget;
  Terminal *left = widget.currentTerminal();
  widget.splitHorizontal();
  Terminal *right = widget.currentTerminal();
  widget.addNewTerminal();
  QVERIFY(widget.setCurrentTerminal(right));
  QVERIFY(widget.setCurrentTerminal(left));
  widget.closeTerminal(0);
  QVERIFY(!widget.isSplit());
  QCOMPARE(widget.terminalCount(), 2);
  QCOMPARE(widget.currentTerminal(), right);
  QVERIFY(!widget.setCurrentTerminal(left));
}

void TestTerminalTabWidget::testProfileMenuAndInvalidProfile() {
  TerminalTabWidget widget;
  auto *button = widget.findChild<QToolButton *>("newTerminalButton");
  QVERIFY(button && button->menu());
  QCOMPARE(button->popupMode(), QToolButton::MenuButtonPopup);
  for (const bool split : {true, false}) {
    QVERIFY(QMetaObject::invokeMethod(button->menu(), "aboutToShow"));
    auto *toggle = button->menu()->findChild<QAction *>("toggleTerminalSplit");
    QVERIFY(toggle);
    toggle->trigger();
    QCOMPARE(widget.isSplit(), split);
  }
  QSignalSpy errors(&widget, &TerminalTabWidget::errorOccurred);
  const int count = widget.terminalCount();
  QVERIFY(!widget.addNewTerminalWithProfile("missing-shell-profile"));
  QCOMPARE(widget.terminalCount(), count);
  QCOMPARE(errors.count(), 1);
}

#ifndef Q_OS_WIN
void TestTerminalTabWidget::testShellPathAndProfileStartup() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  const QString login = directory.filePath("sh");
  QVERIFY(QFile::link("/bin/sh", login));
  auto &profiles = ShellProfileManager::instance();
  const QByteArray oldShell = qgetenv("SHELL");
  const auto restore = qScopeGuard([&]() {
    if (oldShell.isNull())
      qunsetenv("SHELL");
    else
      qputenv("SHELL", oldShell);
    profiles.detectSystemShells();
  });
  qputenv("SHELL", login.toLocal8Bit());
  profiles.detectSystemShells();
  QCOMPARE(profiles.defaultProfile().command, login);

  TerminalTabWidget widget;
  ShellProfile profile("Custom Shell", "/bin/sh", {"-i"});
  profile.environment.insert("LP_PROFILE", "chosen");
  profiles.addProfile(profile);
  Terminal *terminal = widget.addNewTerminalWithProfile(profile.name);
  QVERIFY(terminal);
  QCOMPARE(terminal->shellProfile().name, profile.name);
  auto *view = terminal->findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(view);
  widget.sendTextToTerminal(R"(printf 'PROFILE-%s\n' "$LP_PROFILE")", true);
  QTRY_VERIFY(view->toPlainText().contains("PROFILE-chosen"));
  widget.sendTextToTerminal("exit", true);
  QTRY_VERIFY(!terminal->isRunning());
  QTRY_VERIFY(view->toPlainText().contains("Press Enter"));
}

void TestTerminalTabWidget::testWorkspaceChangePreservesBusySessions() {
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  TerminalTabWidget widget;
  Terminal *editor = widget.currentTerminal();
  // Like exec nvim, this program keeps the login shell's process group.
  editor->sendText(R"(exec sh -c 'printf "\033[?1049h"; exec sleep 30')", true);
  QTRY_VERIFY(editor->hasShellJob());
  widget.executeCommand("sh", {"-c", "exec sleep 30"}, directory.path());
  Terminal *run = widget.currentTerminal();
  QVERIFY(run != editor);
  QTRY_VERIFY(run->hasActiveRunProcess());

  widget.splitHorizontal();
  widget.resetForWorkspace(directory.path());
  QCOMPARE(widget.terminalCount(), 3);
  QVERIFY(!widget.isSplit());
  QCOMPARE(widget.terminalAt(0), editor);
  QCOMPARE(widget.terminalAt(1), run);
  QVERIFY(editor->hasShellJob());
  QVERIFY(run->hasActiveRunProcess());
  QCOMPARE(widget.currentTerminal(), widget.terminalAt(2));
  widget.closeAllTerminals();
  QCOMPARE(widget.terminalCount(), 0);
}

void TestTerminalTabWidget::testCloseRunningTabRequiresConfirmation() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget);
  Terminal *run = widget.currentTerminal();
  run->executeCommand("sh", {"-c", "exec sleep 30"}, QDir::tempPath());
  QTRY_VERIFY(run->hasActiveRunProcess());
  QSignalSpy restarted(run, &Terminal::shellStarted);
  QSignalSpy finished(run, &Terminal::processFinished);
  connect(run, &Terminal::processFinished, run, [run](int) {
    // A configured after-launch command must not start on a closing tab.
    run->executeCommand("sh", {"-c", "exec sleep 30"}, QDir::tempPath());
    QVERIFY(!run->hasActiveRunProcess());
    QVERIFY(!run->startShell());
  });
  auto *tabs = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabs);
  auto *close = qobject_cast<QToolButton *>(
      tabs->tabBar()->tabButton(0, QTabBar::RightSide));
  QVERIFY(close);

  for (const auto answer : {ThemedMessageBox::No, ThemedMessageBox::Yes}) {
    QTimer::singleShot(0, &widget, [answer]() {
      auto *box =
          qobject_cast<ThemedMessageBox *>(QApplication::activeModalWidget());
      QVERIFY(box);
      auto *button = box->button(answer);
      if (!button)
        box->reject();
      QVERIFY(button);
      button->click();
    });
    QTest::mouseClick(close, Qt::LeftButton);
    if (answer == ThemedMessageBox::No) {
      QCOMPARE(widget.currentTerminal(), run);
      QVERIFY(run->hasActiveRunProcess());
    }
  }
  QCOMPARE(widget.terminalCount(), 1);
  QVERIFY(widget.currentTerminal() != run);
  QCOMPARE(finished.count(), 1);
  QCOMPARE(finished.first().first().toInt(), 130);
  QCOMPARE(restarted.count(), 0);
}
#endif

void TestTerminalTabWidget::testAvailableShellProfiles() {
  TerminalTabWidget widget;

  QStringList profiles = widget.availableShellProfiles();
  QVERIFY(!profiles.isEmpty());

  QVERIFY(profiles.size() >= 1);

  for (const QString &profile : profiles) {
    QVERIFY(!profile.isEmpty());
  }

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testIsSplit() {
  TerminalTabWidget widget;

  QVERIFY(!widget.isSplit());

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testSplitHorizontalAddsPane() {
  TerminalTabWidget widget;
  const int initialCount = widget.terminalCount();

  widget.splitHorizontal();

  QVERIFY(widget.isSplit());
  QCOMPARE(widget.terminalCount(), initialCount + 1);
  QVERIFY(widget.findChild<QTabWidget *>("terminalSplitTabs") != nullptr);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testUnsplitKeepsTerminals() {
  TerminalTabWidget widget;

  widget.splitHorizontal();
  const int splitCount = widget.terminalCount();

  widget.unsplit();

  QVERIFY(!widget.isSplit());
  QCOMPARE(widget.terminalCount(), splitCount);
  QVERIFY(widget.findChild<QTabWidget *>("terminalSplitTabs") == nullptr);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testObjectNames() {
  TerminalTabWidget widget;

  QVERIFY(widget.findChild<QSplitter *>("terminalSplitter") != nullptr);
  QVERIFY(widget.findChild<QTabWidget *>("terminalTabs") != nullptr);
  QVERIFY(widget.findChild<QToolButton *>("newTerminalButton") != nullptr);
  QVERIFY(widget.findChild<QToolButton *>("clearTerminalButton") != nullptr);
  QVERIFY(widget.findChild<QToolButton *>("killTerminalButton") != nullptr);
  QVERIFY(widget.findChild<QToolButton *>("closeTerminalPanelButton") !=
          nullptr);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testCloseButtonConfiguration() {
  TerminalTabWidget widget;

  QToolButton *closeButton =
      widget.findChild<QToolButton *>("closeTerminalPanelButton");

  QVERIFY(closeButton != nullptr);
  QVERIFY(closeButton->autoRaise());

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testCloseButtonEmitsSignal() {
  TerminalTabWidget widget;
  QSignalSpy spy(&widget, &TerminalTabWidget::closeRequested);
  QVERIFY(spy.isValid());

  QToolButton *closeButton =
      widget.findChild<QToolButton *>("closeTerminalPanelButton");
  QVERIFY(closeButton != nullptr);

  QTest::mouseClick(closeButton, Qt::LeftButton);
  QCOMPARE(spy.count(), 1);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testKillButtonExists() {
  TerminalTabWidget widget;

  QToolButton *killButton =
      widget.findChild<QToolButton *>("killTerminalButton");

  QVERIFY(killButton != nullptr);
  QVERIFY(!killButton->autoRaise());

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testKillButtonInitialState() {
  TerminalTabWidget widget;

  QToolButton *killButton =
      widget.findChild<QToolButton *>("killTerminalButton");

  QVERIFY(killButton != nullptr);
  QVERIFY(killButton->isEnabled());

  widget.stopCurrentProcess();

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testStopButtonIsVisibleAction() {
  TerminalTabWidget widget;

  QToolButton *stopButton =
      widget.findChild<QToolButton *>("killTerminalButton");

  QVERIFY(stopButton != nullptr);
  QCOMPARE(stopButton->text(), QString("Stop"));
  QCOMPARE(stopButton->toolButtonStyle(), Qt::ToolButtonTextOnly);
  QVERIFY(!stopButton->autoRaise());
  QVERIFY(stopButton->toolTip().contains("Stop"));

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testControlsLiveInTabCorner() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget, QSize(960, 640));

  QWidget *toolbar = widget.findChild<QWidget *>("terminalToolbar");
  QTabWidget *tabWidget = widget.findChild<QTabWidget *>("terminalTabs");
  QSplitter *splitter = widget.findChild<QSplitter *>("terminalSplitter");

  QVERIFY(toolbar != nullptr);
  QVERIFY(tabWidget != nullptr);
  QVERIFY(splitter != nullptr);
  QCOMPARE(tabWidget->cornerWidget(Qt::TopRightCorner), toolbar);
  QVERIFY(splitter->geometry().top() <= tabWidget->geometry().top() + 1);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testNewTerminalButtonClickAddsTab() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget);
  const int initialCount = widget.terminalCount();

  QToolButton *newButton = widget.findChild<QToolButton *>("newTerminalButton");
  QVERIFY(newButton != nullptr);

  QTest::mouseClick(newButton, Qt::LeftButton);
  QCOMPARE(widget.terminalCount(), initialCount + 1);

  auto *view =
      widget.currentTerminal()->findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(view);
  view->setFocus();
  QTRY_VERIFY(view->hasFocus());
  QTest::keyClick(view, Qt::Key_QuoteLeft,
                  Qt::ControlModifier | Qt::ShiftModifier);
  QCOMPARE(widget.terminalCount(), initialCount + 2);

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testMultipleTerminalTabsRemainVisible() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget, QSize(960, 360));

  QTabWidget *tabWidget = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabWidget != nullptr);
  QTabBar *tabBar = tabWidget->tabBar();
  QVERIFY(tabBar != nullptr);

  widget.addNewTerminal();
  widget.addNewTerminal();
  QTest::qWait(50);

  QCOMPARE(tabWidget->count(), 3);
  QVERIFY(tabBar->isVisible());
  QVERIFY(!tabBar->expanding());
  QVERIFY(tabBar->usesScrollButtons());
  for (int i = 0; i < tabBar->count(); ++i) {
    QVERIFY2(tabBar->tabRect(i).width() > 0,
             qPrintable(QString("tab %1 has no visible width").arg(i)));
  }

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testNewTerminalWhileProcessRunsKeepsOldTab() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget, QSize(960, 360));

  QTabWidget *tabWidget = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabWidget != nullptr);
  QTabBar *tabBar = tabWidget->tabBar();
  QVERIFY(tabBar != nullptr);

  Terminal *runningTerminal = widget.currentTerminal();
  QVERIFY(runningTerminal != nullptr);
  runningTerminal->executeCommand("sh", QStringList() << "-c" << "sleep 30",
                                  QDir::tempPath());
  QTRY_VERIFY_WITH_TIMEOUT(runningTerminal->hasActiveRunProcess(), 3000);

  QToolButton *newButton = widget.findChild<QToolButton *>("newTerminalButton");
  QVERIFY(newButton != nullptr);
  QTest::mouseClick(newButton, Qt::LeftButton);
  QTest::qWait(50);

  QCOMPARE(widget.terminalCount(), 2);
  QCOMPARE(tabWidget->count(), 2);
  QCOMPARE(widget.terminalAt(0), runningTerminal);
  QVERIFY(runningTerminal->hasActiveRunProcess());
  QVERIFY(tabBar->tabRect(0).width() > 0);
  QVERIFY(tabBar->tabRect(1).width() > 0);

  runningTerminal->stopProcess();
  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testApplyThemeUpdatesTabStyles() {
  TerminalTabWidget widget;
  Theme theme;
  theme.backgroundColor = QColor("#101820");
  theme.foregroundColor = QColor("#f2f5f7");
  theme.lineNumberAreaColor = QColor("#38444d");
  theme.errorColor = QColor("#ff5c57");

  widget.applyTheme(theme);

  QTabWidget *tabWidget = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabWidget != nullptr);
  const ThemeDefinition &activeTheme = ThemeEngine::instance().activeTheme();
  QVERIFY(tabWidget->styleSheet().contains(activeTheme.colors.termBg.name()));
  QVERIFY(tabWidget->styleSheet().contains(activeTheme.colors.termFg.name()));

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testSnapshotNotEmpty() {
  TerminalTabWidget widget;

  const QPixmap snapshot = UiTestHelpers::captureSnapshot(widget);

  QVERIFY(!snapshot.isNull());
  QCOMPARE(snapshot.size(), widget.size());

  widget.closeAllTerminals();
}

void TestTerminalTabWidget::testTabsHaveVisibleCloseButtons() {
  TerminalTabWidget widget;
  UiTestHelpers::showWidget(widget);
  widget.addNewTerminal();
  QCOMPARE(widget.terminalCount(), 2);

  QTabWidget *tabs = widget.findChild<QTabWidget *>("terminalTabs");
  QVERIFY(tabs != nullptr);
  auto *closeSecond = qobject_cast<QToolButton *>(
      tabs->tabBar()->tabButton(1, QTabBar::RightSide));
  QVERIFY(closeSecond != nullptr);
  QVERIFY(closeSecond->isVisible());
  QVERIFY(!closeSecond->text().isEmpty());

  Terminal *first = widget.terminalAt(0);
  QTest::mouseClick(closeSecond, Qt::LeftButton);
  QCOMPARE(widget.terminalCount(), 1);
  QCOMPARE(widget.terminalAt(0), first);

  widget.closeAllTerminals();
}

QTEST_MAIN(TestTerminalTabWidget)
#include "test_terminaltabwidget.moc"
