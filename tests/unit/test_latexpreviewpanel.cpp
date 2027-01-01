#include "latex/latexpreviewpanel.h"
#include "lsp/lspclient.h"
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QScopeGuard>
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
  void testRecipes();
  void testInvalidRootAndSaveFailure();
  void testOutputAndClean();
  void testQueuedSaveAndStop();
  void testNoOutputAndFinalLog();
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
  QCOMPARE(engineCombo->currentData().toString(), QString());
  QVERIFY(engineCombo->findData("latexmk-xelatex") >= 0);
  QVERIFY(engineCombo->findData("latexmk-lualatex") >= 0);
  QVERIFY(engineCombo->findData("latexmk-latex") >= 0);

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
  write("pdflatex", "#!/bin/sh\necho '%PDF-1.4 %%EOF' > main.pdf\n");
  panel.build();
  QTRY_COMPARE(finished.count(), 2);
  QVERIFY(finished.last().first().toBool());
  QCOMPARE(reported.value(chapter), 0);
#endif
}

namespace {
struct Project {
  QTemporaryDir dir;
  QByteArray originalPath = qgetenv("PATH");
  Project() { qputenv("PATH", dir.path().toUtf8()); }
  ~Project() { qputenv("PATH", originalPath); }

  QString write(const QString &name, const QByteArray &text) {
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
      qFatal("Could not write fixture");
    if (text.startsWith("#!"))
      file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
    return file.fileName();
  }
};
} // namespace

void TestLatexPreviewPanel::testRecipes() {
  Project p;
  const auto main = p.write("-a paper.v2.tex", "% !TeX program = XeLaTeX\n");
  auto plan = LatexBuild::plan(main, {});
  QVERIFY(plan.error.isEmpty());
  QCOMPARE(plan.commands.size(), 1);
  QCOMPARE(plan.commands.first().program, QString("xelatex"));
  QVERIFY(!plan.notice.isEmpty());
  QVERIFY(plan.commands.first().arguments.contains("-no-shell-escape"));
  QCOMPARE(plan.commands.first().arguments.last(),
           QString("./-a paper.v2.tex"));

  p.write("-a paper.v2.tex", "% !TeX program = pdflatex -shell-escape\n");
  QVERIFY(!LatexBuild::plan(main, {}).error.isEmpty());
  // An explicit choice supersedes source comments.
  plan = LatexBuild::plan(main, {"latexmk-lualatex", true, true, false});
  QCOMPARE(plan.commands.size(), 3);
  const auto &tex = plan.commands.first();
  QCOMPARE(tex.program, QString("latexmk"));
  QCOMPARE(tex.arguments.first(), QString("-norc"));
  QVERIFY(tex.arguments.contains("-pdflua"));
  QVERIFY(tex.arguments.contains("-synctex=1"));
  QVERIFY(tex.arguments.contains("-outdir=build"));
  QVERIFY(tex.arguments.contains("-no-shell-escape"));
  QCOMPARE(plan.commands[1].program, QString("makeglossaries"));
  QCOMPARE(plan.commands[1].arguments,
           QStringList({"-d", "build", "./-a paper.v2."}));
  QVERIFY(plan.commands.last().arguments.contains("-g"));
  auto direct = LatexBuild::plan(main, {"pdflatex", true, false, true});
  QCOMPARE(direct.commands.size(), 1);
  QVERIFY(direct.commands.first().arguments.contains("-shell-escape"));
  QVERIFY(
      direct.commands.first().arguments.contains("-output-directory=build"));
}

void TestLatexPreviewPanel::testInvalidRootAndSaveFailure() {
  Project p;
  LatexPreviewPanel panel;
  panel.setFilePath(p.write("one.tex", "% !TeX root = missing.tex\n"));
  auto *log = panel.findChild<QTextBrowser *>();
  QSignalSpy finished(&panel, &LatexPreviewPanel::buildFinished);
  panel.build();
  QCOMPARE(finished.count(), 1);
  QVERIFY(!finished.last().first().toBool());
  QVERIFY(log->toPlainText().contains("missing.tex"));

  panel.setFilePath(p.write("two.tex", "\\documentclass{article}"));
  connect(&panel, &LatexPreviewPanel::aboutToBuild, &panel,
          &LatexPreviewPanel::reportSaveFailure);
  panel.build();
  QCOMPARE(finished.count(), 2);
  QVERIFY(!finished.last().first().toBool());
  QVERIFY(log->toPlainText().contains("save"));
}

void TestLatexPreviewPanel::testOutputAndClean() {
  Project p;
  LatexPreviewPanel panel;
  const auto main =
      p.write("book.tex", "\\documentclass{book}\n\\include{part/one}");
  QVERIFY(QDir(p.dir.path()).mkpath("part"));
  p.write("part/one.tex", "A");
  QVERIFY(LatexBuild::prepareOutputDirectory(main));
  QVERIFY(QFileInfo(p.dir.filePath("build/part")).isDir());
  const auto aux = p.write("build/book.aux", "aux");
  const auto other = p.write("book.aux", "unrelated");
  const auto bbl = p.write("build/book.bbl", "publisher");
  const auto pdf = p.write("build/book.pdf", "%PDF-1.4\n%%EOF\n");
  panel.setFilePath(main);
  auto *open = panel.findChild<QAction *>("latexOpenPdf");
  QVERIFY(!open->isEnabled());
  panel.findChild<QAction *>("latexBuildDirectory")->setChecked(true);
  QVERIFY(open->isEnabled());
  panel.clean();
  QVERIFY(!QFileInfo::exists(aux));
  for (const auto &path : {other, bbl, pdf, main})
    QVERIFY(QFileInfo::exists(path));
  panel.findChild<QAction *>("latexShellEscape")->setChecked(true);
  panel.setFilePath(p.write("another.tex", "\\documentclass{article}"));
  QVERIFY(!panel.findChild<QAction *>("latexShellEscape")->isChecked());
}

void TestLatexPreviewPanel::testQueuedSaveAndStop() {
#ifndef Q_OS_UNIX
  QSKIP("Uses a shell script as the engine");
#else
  Project p;
  const QString main = p.write("book.tex", "\\documentclass{book}");
  p.write("pdflatex", "#!/bin/sh\necho '%PDF-1.4 %%EOF' > book.pdf\n");
  LatexPreviewPanel panel;
  panel.setFilePath(main);
  panel.setAutoBuild(true);
  connect(&panel, &LatexPreviewPanel::aboutToBuild, this,
          [&] { panel.onSourceSaved(main); });
  QSignalSpy finished(&panel, &LatexPreviewPanel::buildFinished);
  panel.build();
  panel.onSourceSaved(main);
  panel.onSourceSaved(main);
  QTRY_COMPARE(finished.count(), 2);
  QVERIFY(finished.first().first().toBool());
  QTest::qWait(650);
  QCOMPARE(finished.count(), 2);

  p.write("pdflatex", "#!/bin/sh\necho ready > running\nexec /bin/sleep 30\n");
  panel.build();
  QTRY_VERIFY(QFileInfo::exists(p.dir.filePath("running")));
  panel.stop();
  QTRY_COMPARE(finished.count(), 3);
  QVERIFY(!finished.last().first().toBool());
  p.write("pdflatex", "#!/bin/sh\necho '%PDF-1.4 %%EOF' > book.pdf\n");
  panel.build();
  QTRY_COMPARE(finished.count(), 4);
  QVERIFY(finished.last().first().toBool());
#endif
}

void TestLatexPreviewPanel::testNoOutputAndFinalLog() {
#ifndef Q_OS_UNIX
  QSKIP("Uses a shell script as the engine");
#else
  Project p;
  LatexPreviewPanel panel;
  panel.setFilePath(p.write("book.tex", "\\documentclass{book}"));
  QSignalSpy finished(&panel, &LatexPreviewPanel::buildFinished);
  p.write("pdflatex", "#!/bin/sh\nexit 0\n");
  panel.build();
  QTRY_COMPARE(finished.count(), 1);
  QVERIFY(!finished.last().first().toBool());
  p.write("book.pdf", "%PDF-1.4\n%%EOF\n");
  p.write("book.log", "Output written on book.pdf\n");
  panel.build();
  QTRY_COMPARE(finished.count(), 2);
  QVERIFY(!finished.last().first().toBool());

  p.write("latexmk",
          "#!/bin/sh\n"
          "echo 'LaTeX Warning: Old citation undefined on input line 2.'\n"
          "echo 'Latexmk: All targets (book.pdf) are up-to-date'\n");
  QSignalSpy reported(&panel, &LatexPreviewPanel::diagnosticsReady);
  panel.build();
  QTRY_COMPARE(finished.count(), 3);
  QVERIFY(finished.last().first().toBool());
  QCOMPARE(reported.count(), 1);
  QVERIFY(reported.first().at(1).value<QList<LspDiagnostic>>().isEmpty());
#endif
}

QTEST_MAIN(TestLatexPreviewPanel)
#include "test_latexpreviewpanel.moc"
