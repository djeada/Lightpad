#include "ui/dialogs/gotolinedialog.h"
#include <QtTest/QtTest>

class TestGoToLineDialog : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void testDialogCreation();
  void testMaxLineDefault();
  void testSetMaxLine();
  void testValidLineNumber_data();
  void testValidLineNumber();
  void testInvalidLineNumber_data();
  void testInvalidLineNumber();

private:
  GoToLineDialog *m_dialog;
};

void TestGoToLineDialog::initTestCase() {
  m_dialog = new GoToLineDialog(nullptr, 100);
}

void TestGoToLineDialog::cleanupTestCase() { delete m_dialog; }

void TestGoToLineDialog::testDialogCreation() { QVERIFY(m_dialog != nullptr); }

void TestGoToLineDialog::testMaxLineDefault() {

  GoToLineDialog dialog(nullptr, 50);

  QCOMPARE(dialog.lineNumber(), -1);
}

void TestGoToLineDialog::testSetMaxLine() {
  GoToLineDialog dialog(nullptr, 50);
  auto *input = dialog.findChild<QLineEdit *>();
  QVERIFY(input);
  QSignalSpy selected(&dialog, &GoToLineDialog::lineSelected);
  dialog.showDialog();

  QTest::keyClicks(input, "200");
  QTest::keyClick(input, Qt::Key_Return);
  QCOMPARE(dialog.lineNumber(), -1);
  QCOMPARE(selected.count(), 0);
  QVERIFY(dialog.isVisible());

  dialog.setMaxLine(200);
  QTest::keyClick(input, Qt::Key_Return);
  QCOMPARE(dialog.lineNumber(), 200);
  QCOMPARE(selected.count(), 1);
  QCOMPARE(selected.at(0).at(0).toInt(), 200);
  QVERIFY(!dialog.isVisible());
}

void TestGoToLineDialog::testValidLineNumber_data() {
  QTest::addColumn<int>("line");
  QTest::newRow("minimum") << 1;
  QTest::newRow("maximum") << 100;
}

void TestGoToLineDialog::testValidLineNumber() {
  QFETCH(int, line);
  GoToLineDialog dialog(nullptr, 100);
  auto *input = dialog.findChild<QLineEdit *>();
  QVERIFY(input);
  QSignalSpy selected(&dialog, &GoToLineDialog::lineSelected);
  dialog.showDialog();
  QVERIFY(dialog.isVisible());

  QTest::keyClicks(input, QString::number(line));
  QTest::keyClick(input, Qt::Key_Return);
  QCOMPARE(dialog.lineNumber(), line);
  QCOMPARE(selected.count(), 1);
  QCOMPARE(selected.at(0).at(0).toInt(), line);
  QVERIFY(!dialog.isVisible());
}

void TestGoToLineDialog::testInvalidLineNumber_data() {
  QTest::addColumn<QString>("text");
  QTest::newRow("empty") << QString();
  QTest::newRow("below minimum") << QString("0");
  QTest::newRow("above maximum") << QString("101");
  QTest::newRow("non-numeric") << QString("abc");
}

void TestGoToLineDialog::testInvalidLineNumber() {
  QFETCH(QString, text);
  GoToLineDialog dialog(nullptr, 100);
  auto *input = dialog.findChild<QLineEdit *>();
  QVERIFY(input);
  QSignalSpy selected(&dialog, &GoToLineDialog::lineSelected);
  dialog.showDialog();

  QTest::keyClicks(input, text);
  QCOMPARE(input->text(), text);
  QTest::keyClick(input, Qt::Key_Return);
  QCOMPARE(dialog.lineNumber(), -1);
  QCOMPARE(selected.count(), 0);
  QVERIFY(dialog.isVisible());
}

QTEST_MAIN(TestGoToLineDialog)
#include "test_gotolinedialog.moc"
