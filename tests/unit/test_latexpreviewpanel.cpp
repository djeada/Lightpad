#include "latex/latexpreviewpanel.h"
#include "lsp/lspclient.h"
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QToolBar>

class TestLatexPreviewPanel : public QObject {
  Q_OBJECT

private slots:
  void testErrorsGoToTheirFile();
  void testIsLatexFile();
  void testSetFilePath();
  void testWidgetStructure();
  void testEngineComboOptions();
  void testBuildSignals();
  void testAutoBuild();
  void testCleanWithNoFile();
  void testBuildWithNoFile();
  void testBuildReportsMissingEngine();
};

void TestLatexPreviewPanel::testIsLatexFile() {
  QVERIFY(LatexPreviewPanel::isLatexFile("tex"));
  QVERIFY(LatexPreviewPanel::isLatexFile("TEX"));
  QVERIFY(LatexPreviewPanel::isLatexFile("sty"));
  QVERIFY(LatexPreviewPanel::isLatexFile("cls"));
  QVERIFY(LatexPreviewPanel::isLatexFile("bib"));
  QVERIFY(LatexPreviewPanel::isLatexFile("ltx"));

  QVERIFY(!LatexPreviewPanel::isLatexFile("txt"));
  QVERIFY(!LatexPreviewPanel::isLatexFile("md"));
  QVERIFY(!LatexPreviewPanel::isLatexFile("cpp"));
}

void TestLatexPreviewPanel::testSetFilePath() {
  LatexPreviewPanel panel;
  panel.setFilePath("/tmp/test/docs/main.tex");

  QCOMPARE(panel.filePath(), QString("/tmp/test/docs/main.tex"));
  QCOMPARE(panel.basePath(), QString("/tmp/test/docs"));
}

void TestLatexPreviewPanel::testWidgetStructure() {
  LatexPreviewPanel panel;

  auto *logBrowser = panel.findChild<QTextBrowser *>("latexPreviewLogBrowser");
  QVERIFY(logBrowser);
  QVERIFY(logBrowser->isReadOnly());

  auto *toolbar = panel.findChild<QToolBar *>("latexPreviewToolbar");
  QVERIFY(toolbar);
  QVERIFY(!toolbar->actions().isEmpty());

  auto *engineCombo = panel.findChild<QComboBox *>("latexEngineCombo");
  QVERIFY(engineCombo);

  auto *statusLabel = panel.findChild<QLabel *>("latexStatusLabel");
  QVERIFY(statusLabel);
  QCOMPARE(statusLabel->text(), QString("Ready"));
}

void TestLatexPreviewPanel::testEngineComboOptions() {
  LatexPreviewPanel panel;

  auto *engineCombo = panel.findChild<QComboBox *>("latexEngineCombo");
  QVERIFY(engineCombo);
  QCOMPARE(engineCombo->count(), 4);

  QStringList engines;
  for (int i = 0; i < engineCombo->count(); ++i) {
    engines << engineCombo->itemText(i);
  }

  QVERIFY(engines.contains("pdflatex"));
  QVERIFY(engines.contains("xelatex"));
  QVERIFY(engines.contains("lualatex"));
  QVERIFY(engines.contains("latexmk"));
}

void TestLatexPreviewPanel::testBuildSignals() {
  LatexPreviewPanel panel;

  QSignalSpy startSpy(&panel, &LatexPreviewPanel::buildStarted);
  QVERIFY(startSpy.isValid());

  QSignalSpy finishSpy(&panel, &LatexPreviewPanel::buildFinished);
  QVERIFY(finishSpy.isValid());

  QSignalSpy diagSpy(&panel, &LatexPreviewPanel::diagnosticsReady);
  QVERIFY(diagSpy.isValid());
}

void TestLatexPreviewPanel::testAutoBuild() {
  LatexPreviewPanel panel;

  QVERIFY(!panel.autoBuild());

  panel.setAutoBuild(true);
  QVERIFY(panel.autoBuild());

  panel.setAutoBuild(false);
  QVERIFY(!panel.autoBuild());
}

void TestLatexPreviewPanel::testCleanWithNoFile() {
  LatexPreviewPanel panel;

  panel.clean();

  auto *logBrowser = panel.findChild<QTextBrowser *>("latexPreviewLogBrowser");
  QVERIFY(logBrowser);
  QVERIFY(logBrowser->toPlainText().contains("No file"));
}

void TestLatexPreviewPanel::testBuildWithNoFile() {
  LatexPreviewPanel panel;

  panel.build();

  auto *logBrowser = panel.findChild<QTextBrowser *>("latexPreviewLogBrowser");
  QVERIFY(logBrowser);
  QVERIFY(logBrowser->toPlainText().contains("No file"));
}

void TestLatexPreviewPanel::testBuildReportsMissingEngine() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString texPath = dir.filePath("doc.tex");
  QFile tex(texPath);
  QVERIFY(tex.open(QIODevice::WriteOnly));
  tex.write("\\documentclass{article}\\begin{document}x\\end{document}\n");
  tex.close();

  const QByteArray previousPath = qgetenv("PATH");
  qputenv("PATH", dir.path().toUtf8());

  LatexPreviewPanel panel;
  panel.setFilePath(texPath);
  QSignalSpy finishSpy(&panel, &LatexPreviewPanel::buildFinished);
  panel.build();
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 5000);
  QCOMPARE(finishSpy.at(0).at(0).toBool(), false);

  QSignalSpy startSpy(&panel, &LatexPreviewPanel::buildStarted);
  panel.build();
  QCOMPARE(startSpy.count(), 1);
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 2, 5000);

  qputenv("PATH", previousPath);
}

void TestLatexPreviewPanel::testErrorsGoToTheirFile() {
#ifndef Q_OS_UNIX
  QSKIP("Uses a shell script as the engine");
#else
  QTemporaryDir dir;
  QVERIFY(QDir(dir.path()).mkpath("chapters"));
  const auto write = [&dir](const QString &name, const QByteArray &text) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
      qFatal("cannot write test file");
    file.write(text);
    file.setPermissions(file.permissions() | QFile::ExeOwner);
    return dir.filePath(name);
  };
  const QString main =
      write("main.tex", "\\documentclass{article}\n\\input{chapters/one}\n");
  const QString chapter = write("chapters/one.tex", "One\n");
  write("pdflatex", "#!/bin/sh\n"
                    "echo \"$max_print_line $*\" > called\n"
                    "echo './chapters/one.tex:2: Undefined control sequence.'\n"
                    "exit 1\n");
  const QByteArray path = qgetenv("PATH");
  qputenv("PATH", dir.path().toUtf8() + ':' + path);
  const auto restore = qScopeGuard([&path]() { qputenv("PATH", path); });

  LatexPreviewPanel panel;
  panel.findChild<QComboBox *>()->setCurrentText("pdflatex");
  panel.setFilePath(chapter);
  QCOMPARE(panel.filePath(), main);
  QHash<QString, int> reported;
  connect(&panel, &LatexPreviewPanel::diagnosticsReady, this,
          [&reported](const QString &file, const QList<LspDiagnostic> &found) {
            reported[file] = found.size();
          });
  QSignalSpy saving(&panel, &LatexPreviewPanel::aboutToBuild);
  QSignalSpy finished(&panel, &LatexPreviewPanel::buildFinished);
  panel.build();
  QCOMPARE(saving.count(), 1);
  QTRY_COMPARE(finished.count(), 1);
  QCOMPARE(reported, (QHash<QString, int>{{main, 0}, {chapter, 1}}));
  QFile called(dir.filePath("called"));
  QVERIFY(called.open(QIODevice::ReadOnly));
  const QByteArray arguments = called.readAll();
  QVERIFY2(arguments.startsWith("10000 ") && arguments.contains("main.tex"),
           arguments);

  // The next good build clears it.
  write("pdflatex", "#!/bin/sh\nexit 0\n");
  panel.build();
  QTRY_COMPARE(finished.count(), 2);
  QCOMPARE(reported.value(chapter), 0);
#endif
}

QTEST_MAIN(TestLatexPreviewPanel)
#include "test_latexpreviewpanel.moc"
