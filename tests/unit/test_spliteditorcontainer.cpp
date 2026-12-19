#include "uitesthelpers.h"

#include "core/lightpadpage.h"
#include "core/lightpadtabwidget.h"
#include "ui/mainwindow.h"
#include "ui/panels/spliteditorcontainer.h"

#include <QLineEdit>
#include <QPointer>
#include <QSignalSpy>
#include <QSplitter>
#include <QToolButton>
#include <QtTest>

class TestSplitEditorContainer : public QObject {
  Q_OBJECT

private slots:
  void testInitialState();
  void testSplitHorizontalAddsGroup();
  void testSplitDividesTheSpaceBesideTheExplorer();
  void testSplitVerticalCreatesNestedSplitter();
  void testFocusNavigationTracksCurrentGroup();
  void testCloseCurrentGroupRestoresSingleGroup();
  void testClosingFirstGroupTransfersExplorer();
  void testClosingNestedGroupRemovesEmptySplitter();
  void testClosingHorizontalGroupKeepsVerticalLayout();
  void testNestedGroupsStayVisibleInNavigationOrder();
  void testUnsplitAllRestoresSingleGroup();
  void testFocusEventUpdatesCurrentGroup();
  void testMovingFocusToChildKeepsItThere();
  void testSnapshotNotEmpty();
  void testTabThemeUsesThemeDrivenColors();
  void testCloseGuardCancelKeepsTab();
  void testClosedTabPageIsDeletedAndReported();
  void testCloseButtonAsksCloseGuard();
  void testCloseAllTabsStopsAtCancelledTab();
  void testCloseOtherTabsRespectsGuard();
  void testCloseCurrentGroupCancelledByGuard();
  void testUnsplitAllCancelledByGuard();
  void testKeyboardTabReorderingKeepsDocumentsAndSentinel();
  void testLongTabsLeaveRoomForOtherFiles();
  void testNestedSplittersKeepUsableGrabAreas();
  void testManyTabsScrollAndKeepNewTabVisible();

private:
  static QWidget *insertPlainTab(LightpadTabWidget &tabWidget,
                                 const QString &title);
  QSplitter *findRootSplitter(SplitEditorContainer &container);
};

QSplitter *
TestSplitEditorContainer::findRootSplitter(SplitEditorContainer &container) {
  return container.findChild<QSplitter *>("splitEditorRootSplitter");
}

void TestSplitEditorContainer::testInitialState() {
  SplitEditorContainer container;

  QCOMPARE(container.objectName(), QString("splitEditorContainer"));
  QCOMPARE(container.groupCount(), 1);
  QVERIFY(container.currentTabWidget() != nullptr);
  QVERIFY(findRootSplitter(container) != nullptr);
  QCOMPARE(findRootSplitter(container)->count(), 1);
}

void TestSplitEditorContainer::testSplitHorizontalAddsGroup() {
  SplitEditorContainer container;
  QSignalSpy splitSpy(&container, &SplitEditorContainer::splitCountChanged);
  QSignalSpy currentSpy(&container, &SplitEditorContainer::currentGroupChanged);

  LightpadTabWidget *newGroup = container.splitHorizontal();

  QVERIFY(newGroup != nullptr);
  QCOMPARE(container.groupCount(), 2);
  QCOMPARE(container.currentTabWidget(), newGroup);
  QCOMPARE(findRootSplitter(container)->count(), 2);
  QVERIFY(splitSpy.count() >= 1);
  QVERIFY(currentSpy.count() >= 1);
}

void TestSplitEditorContainer::testSplitDividesTheSpaceBesideTheExplorer() {
  SplitEditorContainer container;
  auto *left = container.currentTabWidget();
  auto *page = new LightpadPage(left);
  left->insertTab(0, page, "code.cpp");
  left->setCurrentIndex(0);
  page->setTreeViewVisible(true);
  container.resize(1200, 600);
  UiTestHelpers::showWidget(container);
  auto *explorer = page->findChild<QSplitter *>("explorerSplitter");
  QVERIFY(explorer && page->getTreeView()->isVisible());
  const int sidebarWidth = explorer->sizes().first();
  QVERIFY(sidebarWidth > 0);

  auto *right = container.splitHorizontal();
  QTRY_VERIFY(right && right->isVisible());
  QCOMPARE(explorer->sizes().first(), sidebarWidth);
  QVERIFY(qAbs(explorer->sizes().last() - right->width()) <= 5);
}

void TestSplitEditorContainer::testSplitVerticalCreatesNestedSplitter() {
  SplitEditorContainer container;
  container.splitVertical();

  QList<QSplitter *> splitters = container.findChildren<QSplitter *>();
  QVERIFY(splitters.size() >= 2);

  bool foundVerticalSplitter = false;
  for (QSplitter *splitter : splitters) {
    if (splitter != findRootSplitter(container) &&
        splitter->orientation() == Qt::Vertical) {
      foundVerticalSplitter = true;
      break;
    }
  }

  QVERIFY(foundVerticalSplitter);
  QCOMPARE(container.groupCount(), 2);
}

void TestSplitEditorContainer::testFocusNavigationTracksCurrentGroup() {
  SplitEditorContainer container;
  LightpadTabWidget *firstGroup = container.currentTabWidget();
  LightpadTabWidget *secondGroup = container.splitHorizontal();
  QVERIFY(firstGroup != nullptr);
  QVERIFY(secondGroup != nullptr);

  container.focusPreviousGroup();
  QCOMPARE(container.currentTabWidget(), firstGroup);

  container.focusNextGroup();
  QCOMPARE(container.currentTabWidget(), secondGroup);
}

void TestSplitEditorContainer::testCloseCurrentGroupRestoresSingleGroup() {
  SplitEditorContainer container;
  LightpadTabWidget *firstGroup = container.currentTabWidget();
  QVERIFY(container.splitHorizontal() != nullptr);

  QVERIFY(container.closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  QCOMPARE(container.groupCount(), 1);
  QCOMPARE(container.currentTabWidget(), firstGroup);
  QCOMPARE(findRootSplitter(container)->count(), 1);
}

void TestSplitEditorContainer::testClosingFirstGroupTransfersExplorer() {
  SplitEditorContainer container;
  auto *first = container.currentTabWidget();
  auto *second = container.splitHorizontal();
  QVERIFY(first->property("lightpadSidebarHost").toBool());
  container.setCurrentTabWidget(first);
  QVERIFY(container.closeCurrentGroup());
  QCOMPARE(container.currentTabWidget(), second);
  QVERIFY(second->property("lightpadSidebarHost").toBool());
  QCOMPARE(findRootSplitter(container)->count(), 1);
}

void TestSplitEditorContainer::testClosingNestedGroupRemovesEmptySplitter() {
  SplitEditorContainer container;
  auto *right = container.splitHorizontal();
  container.splitVertical();
  QVERIFY(container.closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  auto *root = findRootSplitter(container);
  QCOMPARE(root->count(), 2);
  QCOMPARE(root->widget(1), right);
  QCOMPARE(container.findChildren<QSplitter *>().size(), 1);
}

void TestSplitEditorContainer::testClosingHorizontalGroupKeepsVerticalLayout() {
  SplitEditorContainer container;
  auto *left = container.currentTabWidget();
  auto *top = container.splitHorizontal();
  auto *bottom = container.splitVertical();
  container.setCurrentTabWidget(left);
  QVERIFY(container.closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  auto *splitter = qobject_cast<QSplitter *>(top->parentWidget());
  QVERIFY(splitter);
  QCOMPARE(splitter->orientation(), Qt::Vertical);
  QCOMPARE(splitter->widget(0), top);
  QCOMPARE(splitter->widget(1), bottom);
  QVERIFY(top->property("lightpadSidebarHost").toBool());
}

void TestSplitEditorContainer::testNestedGroupsStayVisibleInNavigationOrder() {
  SplitEditorContainer container;
  container.resize(1000, 700);
  UiTestHelpers::showWidget(container);
  auto *left = container.currentTabWidget();
  auto *right = container.splitHorizontal();
  container.setCurrentTabWidget(left);
  auto *bottom = container.splitVertical();
  QTRY_VERIFY(left->isVisible() && bottom->isVisible() && right->isVisible());
  QTRY_VERIFY(left->height() > 0 && bottom->height() > 0);
  QCOMPARE(container.allTabWidgets(),
           QList<LightpadTabWidget *>({left, bottom, right}));
  container.focusNextGroup();
  QCOMPARE(container.currentTabWidget(), right);
  container.focusNextGroup();
  QCOMPARE(container.currentTabWidget(), left);
  QVERIFY(container.closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCOMPARE(container.currentTabWidget(), bottom);
  QTRY_VERIFY(bottom->isVisible() && right->isVisible());
  QCOMPARE(findRootSplitter(container)->widget(0), bottom);
}

void TestSplitEditorContainer::testUnsplitAllRestoresSingleGroup() {
  SplitEditorContainer container;
  QVERIFY(container.splitHorizontal() != nullptr);
  QVERIFY(container.splitVertical() != nullptr);
  QVERIFY(container.groupCount() >= 2);

  container.unsplitAll();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  QCOMPARE(container.groupCount(), 1);
  QCOMPARE(findRootSplitter(container)->count(), 1);
  QVERIFY(!container.hasSplits());
}

void TestSplitEditorContainer::testFocusEventUpdatesCurrentGroup() {
  SplitEditorContainer container;
  UiTestHelpers::showWidget(container);
  LightpadTabWidget *firstGroup = container.currentTabWidget();
  LightpadTabWidget *secondGroup = container.splitHorizontal();
  QVERIFY(firstGroup != nullptr);
  QVERIFY(secondGroup != nullptr);

  firstGroup->setFocus();
  QApplication::processEvents();
  QTest::qWait(20);

  QCOMPARE(container.currentTabWidget(), firstGroup);
}

void TestSplitEditorContainer::testMovingFocusToChildKeepsItThere() {
  SplitEditorContainer container;
  auto *left = container.currentTabWidget();
  auto *edit = new QLineEdit(insertPlainTab(*left, "left"));
  left->setCurrentIndex(0);
  auto *right = container.splitHorizontal();
  insertPlainTab(*right, "right");
  right->setCurrentIndex(0);
  UiTestHelpers::showWidget(container);
  right->setFocus();
  QTRY_COMPARE(container.currentTabWidget(), right);
  edit->setFocus();
  QTRY_COMPARE(container.currentTabWidget(), left);
  QCOMPARE(QApplication::focusWidget(), edit);
}

void TestSplitEditorContainer::testSnapshotNotEmpty() {
  SplitEditorContainer container;
  container.splitHorizontal();

  const QPixmap snapshot = UiTestHelpers::captureSnapshot(container);

  QVERIFY(!snapshot.isNull());
  QCOMPARE(snapshot.size(), container.size());
}

void TestSplitEditorContainer::testTabThemeUsesThemeDrivenColors() {
  LightpadTabWidget tabWidget;
  tabWidget.addTab(new QWidget(&tabWidget), QStringLiteral("main.cpp"));
  tabWidget.setTheme("#101820", "#f2f5f7", "#17232d", "#23435b", "#61dafb",
                     "#314657");

  const QString style = tabWidget.styleSheet();
  QVERIFY(style.contains("#23435b"));
  QVERIFY(style.contains("#61dafb"));
  QVERIFY(style.contains("border-radius: 0px;"));
  QVERIFY(style.contains("border-right: 1px solid #314657;"));
  QVERIFY(style.contains("QToolButton#AddTabButton"));

  auto *closeButton = qobject_cast<QToolButton *>(
      tabWidget.tabBar()->tabButton(0, QTabBar::RightSide));
  QVERIFY(closeButton != nullptr);
  QVERIFY(closeButton->styleSheet().contains("#23435b"));
  QVERIFY(closeButton->styleSheet().contains("#61dafb"));
  QVERIFY(!closeButton->styleSheet().contains("#e81123"));
}

QWidget *TestSplitEditorContainer::insertPlainTab(LightpadTabWidget &tabWidget,
                                                  const QString &title) {
  auto *page = new QWidget(&tabWidget);
  tabWidget.insertTab(tabWidget.count() - 1, page, title);
  return page;
}

void TestSplitEditorContainer::testCloseGuardCancelKeepsTab() {
  LightpadTabWidget tabWidget;
  QWidget *page = insertPlainTab(tabWidget, QStringLiteral("dirty.cpp"));
  const int countBefore = tabWidget.count();

  int guardCalls = 0;
  tabWidget.setCloseGuard([&guardCalls](LightpadTabWidget *, int) {
    ++guardCalls;
    return false;
  });
  QSignalSpy closedSpy(&tabWidget, &LightpadTabWidget::tabClosed);

  QVERIFY(!tabWidget.requestCloseTab(tabWidget.indexOf(page)));
  QVERIFY(!tabWidget.closeAllTabs());

  QCOMPARE(guardCalls, 2);
  QCOMPARE(tabWidget.count(), countBefore);
  QVERIFY(tabWidget.indexOf(page) >= 0);
  QCOMPARE(closedSpy.count(), 0);
}

void TestSplitEditorContainer::testClosedTabPageIsDeletedAndReported() {
  LightpadTabWidget tabWidget;
  QPointer<QWidget> page = insertPlainTab(tabWidget, QStringLiteral("a.cpp"));
  insertPlainTab(tabWidget, QStringLiteral("b.cpp"));
  tabWidget.setCloseGuard([](LightpadTabWidget *, int) { return true; });
  QSignalSpy closedSpy(&tabWidget, &LightpadTabWidget::tabClosed);

  QVERIFY(tabWidget.requestCloseTab(tabWidget.indexOf(page)));
  QCOMPARE(closedSpy.count(), 1);
  QVERIFY(tabWidget.indexOf(page) < 0);

  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QVERIFY(page.isNull());
}

void TestSplitEditorContainer::testCloseButtonAsksCloseGuard() {
  LightpadTabWidget tabWidget;
  QWidget *page = insertPlainTab(tabWidget, QStringLiteral("dirty.cpp"));
  bool allowClose = false;
  tabWidget.setCloseGuard(
      [&allowClose](LightpadTabWidget *, int) { return allowClose; });

  auto *closeButton =
      qobject_cast<QAbstractButton *>(tabWidget.tabBar()->tabButton(
          tabWidget.indexOf(page), QTabBar::RightSide));
  QVERIFY(closeButton != nullptr);

  closeButton->click();
  QVERIFY(tabWidget.indexOf(page) >= 0);

  allowClose = true;
  closeButton->click();
  QVERIFY(tabWidget.indexOf(page) < 0);
}

void TestSplitEditorContainer::testCloseAllTabsStopsAtCancelledTab() {
  LightpadTabWidget tabWidget;
  QWidget *first = insertPlainTab(tabWidget, QStringLiteral("first.cpp"));
  QWidget *dirty = insertPlainTab(tabWidget, QStringLiteral("dirty.cpp"));
  QWidget *last = insertPlainTab(tabWidget, QStringLiteral("last.cpp"));
  tabWidget.setCloseGuard([dirty](LightpadTabWidget *owner, int index) {
    return owner->widget(index) != dirty;
  });

  QVERIFY(!tabWidget.closeAllTabs());

  QVERIFY(tabWidget.indexOf(last) < 0);
  QVERIFY(tabWidget.indexOf(dirty) >= 0);
  QVERIFY(tabWidget.indexOf(first) >= 0);
}

void TestSplitEditorContainer::testCloseOtherTabsRespectsGuard() {
  LightpadTabWidget tabWidget;
  QWidget *keep = insertPlainTab(tabWidget, QStringLiteral("keep.cpp"));
  QWidget *dirty = insertPlainTab(tabWidget, QStringLiteral("dirty.cpp"));
  QWidget *clean = insertPlainTab(tabWidget, QStringLiteral("clean.cpp"));
  tabWidget.setCloseGuard([dirty](LightpadTabWidget *owner, int index) {
    return owner->widget(index) != dirty;
  });

  auto *tabBar = qobject_cast<LightpadTabBar *>(tabWidget.tabBar());
  QVERIFY(tabBar != nullptr);
  emit tabBar->closeOtherTabs(tabWidget.indexOf(keep));

  QVERIFY(tabWidget.indexOf(keep) >= 0);
  QVERIFY(tabWidget.indexOf(dirty) >= 0);
  QVERIFY(tabWidget.indexOf(clean) < 0);
}

void TestSplitEditorContainer::testCloseCurrentGroupCancelledByGuard() {
  SplitEditorContainer container;
  LightpadTabWidget *secondGroup = container.splitHorizontal();
  QVERIFY(secondGroup != nullptr);
  QWidget *dirty = insertPlainTab(*secondGroup, QStringLiteral("dirty.cpp"));
  secondGroup->setCloseGuard([dirty](LightpadTabWidget *owner, int index) {
    return owner->widget(index) != dirty;
  });

  QVERIFY(!container.closeCurrentGroup());
  QCOMPARE(container.groupCount(), 2);
  QVERIFY(secondGroup->indexOf(dirty) >= 0);

  secondGroup->setCloseGuard([](LightpadTabWidget *, int) { return true; });
  QVERIFY(container.closeCurrentGroup());
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCOMPARE(container.groupCount(), 1);
}

void TestSplitEditorContainer::testUnsplitAllCancelledByGuard() {
  SplitEditorContainer container;
  LightpadTabWidget *secondGroup = container.splitHorizontal();
  QVERIFY(secondGroup != nullptr);
  QWidget *dirty = insertPlainTab(*secondGroup, QStringLiteral("dirty.cpp"));
  secondGroup->setCloseGuard([dirty](LightpadTabWidget *owner, int index) {
    return owner->widget(index) != dirty;
  });

  QVERIFY(!container.unsplitAll());
  QCOMPARE(container.groupCount(), 2);
  QVERIFY(container.hasSplits());
}

void TestSplitEditorContainer::
    testKeyboardTabReorderingKeepsDocumentsAndSentinel() {
  LightpadTabWidget tabs;
  auto *first = new LightpadPage(&tabs);
  auto *second = new LightpadPage(&tabs);
  tabs.insertTab(tabs.count() - 1, first, "first.cpp");
  tabs.insertTab(tabs.count() - 1, second, "second.sql");
  QWidget *sentinel = tabs.widget(tabs.count() - 1);
  tabs.setFilePath(tabs.indexOf(first), "first.cpp");
  tabs.setFilePath(tabs.indexOf(second), "second.sql");
  tabs.setCurrentWidget(first);
  tabs.resize(800, 400);
  tabs.show();
  tabs.activateWindow();
  tabs.setFocus();
  QTest::qWait(20);
  QTest::keyClick(&tabs, Qt::Key_PageDown,
                  Qt::ControlModifier | Qt::ShiftModifier);
  QTRY_COMPARE(tabs.widget(1), first);
  QCOMPARE(tabs.currentWidget(), first);
  QCOMPARE(tabs.getFilePath(1), QString("first.cpp"));
  QTest::keyClick(&tabs, Qt::Key_PageDown,
                  Qt::ControlModifier | Qt::ShiftModifier);
  QCOMPARE(tabs.widget(tabs.count() - 1), sentinel);
  QCOMPARE(tabs.currentWidget(), first);
  QTest::keyClick(&tabs, Qt::Key_PageUp, Qt::ControlModifier);
  QTRY_COMPARE(tabs.currentWidget(), second);
  QCOMPARE(tabs.getFilePath(0), QString("second.sql"));
}

void TestSplitEditorContainer::testLongTabsLeaveRoomForOtherFiles() {
  LightpadTabWidget tabs;
  insertPlainTab(tabs, QString(180, 'x') + ".cpp");
  insertPlainTab(tabs, "main.cpp");
  tabs.resize(800, 400);
  tabs.show();
  QTest::qWait(20);
  auto *bar = tabs.findChild<LightpadTabBar *>();
  QVERIFY(bar);
  QVERIFY(bar->tabRect(0).width() <= 240);
  QVERIFY(bar->tabRect(1).right() < tabs.width());
  QVERIFY(bar->tabRect(tabs.count() - 1).width() <= 40);
  QCOMPARE(tabs.tabText(0), QString(180, 'x') + ".cpp");
}

void TestSplitEditorContainer::testNestedSplittersKeepUsableGrabAreas() {
  SplitEditorContainer container;
  container.resize(1000, 700);
  container.show();
  container.splitHorizontal();
  container.splitVertical();
  for (auto *splitter : container.findChildren<QSplitter *>())
    QVERIFY(splitter->handleWidth() >= 5);
}

void TestSplitEditorContainer::testManyTabsScrollAndKeepNewTabVisible() {
  LightpadTabWidget tabs;
  for (int i = 0; i < 12; ++i)
    insertPlainTab(tabs, QString("document_with_a_long_name_%1.cpp").arg(i));
  tabs.setUsesScrollButtons(false);
  tabs.setTheme("#101418", "#c5d1dc", "#181e24", "#202a31", "#7effc5",
                "#27333a");
  tabs.resize(500, 400);
  tabs.show();
  tabs.setCurrentIndex(10);
  QTest::qWait(20);
  QVERIFY(tabs.usesScrollButtons());
  auto *plus = tabs.findChild<QToolButton *>("AddTabButton");
  QVERIFY(plus);
  QVERIFY(plus->isVisible());
  QCOMPARE(tabs.cornerWidget(Qt::TopRightCorner), plus);
  QVERIFY(tabs.rect().contains(plus->mapTo(&tabs, plus->rect().center())));
  auto *bar = tabs.findChild<LightpadTabBar *>();
  QVERIFY(bar->tabRect(10).intersects(bar->rect()));
}

QTEST_MAIN(TestSplitEditorContainer)
#include "test_spliteditorcontainer.moc"
