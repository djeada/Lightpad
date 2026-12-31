#include "ui/hierarchypanel.h"

#include <QFileSystemWatcher>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextDocumentFragment>
#include <QTreeWidget>
#include <QtTest>

class TestHierarchyPanel : public QObject {
  Q_OBJECT

  QTemporaryDir m_dir;
  QString m_uri;
  LspClient m_client;
  HierarchyPanel m_panel;
  QTreeWidget *m_tree = m_panel.findChild<QTreeWidget *>("hierarchyTree");
  QPushButton *m_direction =
      m_panel.findChild<QPushButton *>("hierarchyDirection");

  QTreeWidgetItem *root() const { return m_tree->topLevelItem(0); }
  QString firstChild() const {
    return root() && root()->childCount() ? root()->child(0)->text(0) : QString();
  }

private slots:
  void initTestCase() {
    QFile source(m_dir.filePath("my file.cpp"));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("void root();\nvoid caller();\nvoid callee();\n");
    m_uri = QUrl::fromLocalFile(source.fileName()).toString(QUrl::FullyEncoded);
    QVERIFY(m_tree && m_direction);
    m_panel.show();
    m_tree->setFocus();
    QVERIFY(m_client.start(FAKE_LSP_SERVER_PATH, {"--full"}));
    QTRY_VERIFY(m_client.isReady());
  }

  void callsAndRecursion() {
    m_panel.start(&m_client, false, m_uri, {0, 5});
    QTRY_COMPARE(firstChild(), QString("caller"));
    QVERIFY(!m_tree->accessibleName().isEmpty());
    auto *caller = root()->child(0);
    QCOMPARE(caller->childCount(), 0);
    QCOMPARE(caller->text(1), QString("my file.cpp:2"));
    QCOMPARE(QTextDocumentFragment::fromHtml(caller->toolTip(0)).toPlainText(),
             QString("const Box<int> &"));
    QSignalSpy opened(&m_panel, &HierarchyPanel::openLocation);
    QTest::mouseClick(m_tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                      m_tree->visualItemRect(caller).center());
    QCOMPARE(m_tree->currentItem(), caller);
    QCOMPARE(opened.size(), 0);
    auto *preview = m_panel.findChild<QPlainTextEdit *>("hierarchyPreview");
    QVERIFY(preview->toPlainText().contains("void caller();"));
    QTest::keyClick(m_tree, Qt::Key_Return);
    QCOMPARE(opened.size(), 1);
    QCOMPARE(QFileInfo(QUrl(opened.first().at(0).toString()).toLocalFile()),
             QFileInfo(QUrl(m_uri).toLocalFile()));
    QCOMPARE(opened.first().at(1).toInt(), 1);
    QCOMPARE(opened.first().at(2).toInt(), 0);
    QTest::keyClick(m_tree, Qt::Key_Right);
    QTRY_COMPARE(caller->childCount(), 1);
    auto *cycle = caller->child(0);
    QVERIFY(cycle->text(0).contains("recursive"));
    QCOMPARE(cycle->childIndicatorPolicy(),
             QTreeWidgetItem::DontShowIndicatorWhenChildless);
    const auto text = m_panel.exportTree(false);
    QVERIFY(text.contains("\n  caller (my file.cpp:2)"));
    QVERIFY(text.contains("\n    root (recursive)"));
    const auto graph = m_panel.exportTree(true);
    QVERIFY(graph.startsWith("flowchart TD"));
    QVERIFY(graph.contains("n0 --> n1"));
    QVERIFY(graph.contains("n1 --> n2"));
    caller->setText(0, "operator\"\"]\n<A&B>");
    QVERIFY(m_panel.exportTree(true).contains("operator#34;#34;] #60;A#38;B#62;"));
    m_direction->click();
    QTRY_COMPARE(firstChild(), QString("callee"));
    QVERIFY(!m_panel.exportTree(false).contains("caller"));
  }

  void newerSearchWins() {
    // The server holds line 51 until it has answered the next prepare.
    m_panel.start(&m_client, false, m_uri, {51, 0});
    m_panel.start(&m_client, true, m_uri, {0, 0});
    QTRY_COMPARE(firstChild(), QString("Base"));
    QCOMPARE(root()->text(0), QString("Root"));
    QCOMPARE(m_tree->topLevelItemCount(), 1);
    m_direction->click();
    QTRY_COMPARE(firstChild(), QString("Derived"));
  }

  void retryDuringIndexing() {
    m_panel.start(&m_client, false, m_uri, {54, 0});
    QTRY_COMPARE(firstChild(), QString("caller"));
  }

  void lateBranchAfterDirectionSwitch() {
    m_panel.start(&m_client, false, m_uri, {55, 0});
    QTRY_VERIFY(root() && root()->isExpanded());
    QCOMPARE(root()->childCount(), 0);
    m_direction->click();
    QTRY_COMPARE(firstChild(), QString("callee"));
    QCOMPARE(root()->childCount(), 1);
  }

  void changedFiles() {
    m_panel.start(&m_client, false, m_uri, {0, 0});
    QTRY_COMPARE(firstChild(), QString("caller"));
    auto *warning = m_panel.findChild<QLabel *>("hierarchyChanged");
    m_panel.markChanged(m_uri + ".other");
    QVERIFY(warning->isHidden());
    m_panel.markChanged(m_uri);
    QVERIFY(warning->isVisible());
    m_panel.start(&m_client, false, m_uri, {0, 0});
    QTRY_COMPARE(firstChild(), QString("caller"));
    QVERIFY(warning->isHidden());
    QFile source(QUrl(m_uri).toLocalFile());
    QVERIFY(source.open(QIODevice::Append));
    source.write("// changed\n");
    source.close();
    QTRY_VERIFY(warning->isVisible());
  }

  void largeHierarchy() {
    for (int i = 0; i < 270; ++i) {
      QFile file(m_dir.filePath(QString("file%1.cpp").arg(i)));
      QVERIFY(file.open(QIODevice::WriteOnly));
    }
    m_panel.start(&m_client, false, m_uri, {50, 0});
    QTRY_VERIFY_WITH_TIMEOUT(root() && root()->childCount() == 5000, 10000);
    QTest::keyClick(m_tree, Qt::Key_End);
    QCOMPARE(m_tree->currentItem()->text(0), QString("caller4999"));
    QCOMPARE(root()->child(4999)->childCount(), 0);
    auto *watcher = m_panel.findChild<QFileSystemWatcher *>();
    QTRY_COMPARE(watcher->files().size(), 256);
  }

  void emptyAndFailedSearch() {
    auto *status = m_panel.findChild<QLabel *>("hierarchyStatus");
    m_panel.start(&m_client, false, m_uri, {52, 0});
    QTRY_VERIFY(status->text().contains("No callable"));
    QVERIFY(!root());
    m_panel.start(&m_client, true, m_uri, {53, 0});
    QTRY_VERIFY(status->text().contains("hierarchy failed"));
    QVERIFY(!root());
  }
};

QTEST_MAIN(TestHierarchyPanel)
#include "test_hierarchypanel.moc"
