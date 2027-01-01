#include "latex/latexsynctex.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

namespace {
bool writeFile(const QString &path, const QByteArray &contents) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) &&
         file.write(contents) == contents.size();
}
} // namespace

class TestLatexSyncTex : public QObject {
  Q_OBJECT

private slots:
  void testProjectBoundaryAndCommandHooks();
  void testRealChapterRoundTrip();
};

void TestLatexSyncTex::testProjectBoundaryAndCommandHooks() {
#ifndef Q_OS_UNIX
  QSKIP("Uses a shell script as a stand-in for synctex");
#else
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString root = dir.filePath("project");
  QVERIFY(QDir().mkpath(root));
  const QString program = dir.filePath("synctex");
  QVERIFY(writeFile(program,
                    "#!/bin/sh\n"
                    "test \"$LC_ALL\" = C || exit 1\n"
                    "test -z \"$SYNCTEX_VIEWER$SYNCTEX_EDITOR\" || exit 2\n"
                    "/bin/cat reply\n"));
  QVERIFY(QFile::setPermissions(program, QFile::ReadOwner | QFile::ExeOwner));
  const auto path = qgetenv("PATH");
  const auto viewer = qgetenv("SYNCTEX_VIEWER");
  const auto editor = qgetenv("SYNCTEX_EDITOR");
  const auto restore = qScopeGuard([&]() {
    qputenv("PATH", path);
    if (viewer.isNull())
      qunsetenv("SYNCTEX_VIEWER");
    else
      qputenv("SYNCTEX_VIEWER", viewer);
    if (editor.isNull())
      qunsetenv("SYNCTEX_EDITOR");
    else
      qputenv("SYNCTEX_EDITOR", editor);
  });
  qputenv("PATH", dir.path().toUtf8());
  qputenv("SYNCTEX_VIEWER", "unexpected");
  qputenv("SYNCTEX_EDITOR", "unexpected");

  const QString chapter = root + "/in project.tex";
  QVERIFY(writeFile(chapter, "Hello\n"));
  QVERIFY(writeFile(root + "/main.aux", "auxiliary\n"));
  QVERIFY(writeFile(dir.filePath("outside.tex"), "Outside\n"));
  QVERIFY(QFile::link(dir.filePath("outside.tex"), root + "/link.tex"));
  QObject context;
  const QString reply = root + "/reply";
  QVERIFY(
      writeFile(reply, "Page:2\r\nx:12.5\r\ny:38.75\r\nPage:3\nx:0\ny:0\n"));
  int calls = 0;
  LatexSyncTex::view(&context, root, "main.pdf", chapter, 1,
                     [&](int page, QPointF point, QString error) {
                       ++calls;
                       QVERIFY2(error.isEmpty(), qPrintable(error));
                       QCOMPARE(page, 2);
                       QCOMPARE(point, QPointF(12.5, 38.75));
                     });
  QTRY_COMPARE(calls, 1);
  for (const QString &name :
       QStringList{"./in project.tex", "../outside.tex", "link.tex",
                   "missing.tex", "main.aux"}) {
    QVERIFY(writeFile(reply, "Input:" + name.toUtf8() + "\nLine:1\n"));
    const int expected = calls + 1;
    LatexSyncTex::edit(&context, root, "main.pdf", 2, {12.5, 38.75},
                       [&](QString file, int line, QString error) {
                         ++calls;
                         if (name.startsWith("./")) {
                           QVERIFY2(error.isEmpty(), qPrintable(error));
                           QCOMPARE(file,
                                    QFileInfo(chapter).canonicalFilePath());
                           QCOMPARE(line, 1);
                         } else {
                           QVERIFY(!error.isEmpty());
                           QVERIFY(file.isEmpty());
                           QCOMPARE(line, 0);
                         }
                       });
    QTRY_COMPARE(calls, expected);
  }
  QVERIFY(writeFile(reply, "Page:1\nx:nan\ny:2\n"));
  const int beforeFailure = calls;
  LatexSyncTex::view(&context, root, "main.pdf", chapter, 1,
                     [&](int page, QPointF, QString error) {
                       ++calls;
                       QCOMPARE(page, 0);
                       QVERIFY(!error.isEmpty());
                     });
  QTRY_COMPARE(calls, beforeFailure + 1);
  QVERIFY(QFile::remove(program));
  LatexSyncTex::view(&context, root, "main.pdf", chapter, 1,
                     [&](int page, QPointF, QString error) {
                       ++calls;
                       QCOMPARE(page, 0);
                       QVERIFY(error.contains("synctex"));
                     });
  QTRY_COMPARE(calls, beforeFailure + 2);
#endif
}

void TestLatexSyncTex::testRealChapterRoundTrip() {
  if (QStandardPaths::findExecutable("pdflatex").isEmpty() ||
      QStandardPaths::findExecutable("synctex").isEmpty())
    QSKIP("Requires pdflatex and synctex");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir(dir.path()).mkpath("chapters"));
  QVERIFY(QDir(dir.path()).mkpath("build"));
  const QString chapter = dir.filePath("chapters/intro.tex");
  const QString pdf = dir.filePath("build/some paper.pdf");
  QVERIFY(writeFile(dir.filePath("some paper.tex"),
                    "\\documentclass{article}\n\\begin{document}\n"
                    "\\input{chapters/intro}\n\\end{document}\n"));
  QVERIFY(writeFile(chapter, "% chapter\n\\noindent A round trip.\\par\n"));
  QProcess tex;
  tex.setWorkingDirectory(dir.path());
  tex.start("pdflatex", {"-no-shell-escape", "-synctex=1", "-halt-on-error",
                         "-interaction=nonstopmode", "-output-directory=build",
                         "some paper.tex"});
  QVERIFY(tex.waitForFinished());
  QVERIFY2(tex.exitCode() == 0, tex.readAllStandardOutput().constData());

  QObject context;
  int page = 0;
  QPointF point;
  QString error;
  LatexSyncTex::view(&context, dir.path(), pdf, chapter, 2,
                     [&](int result, QPointF location, QString failure) {
                       page = result;
                       point = location;
                       error = failure;
                     });
  QTRY_VERIFY(page || !error.isEmpty());
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QCOMPARE(page, 1);
  QVERIFY(point.x() > 0 && point.y() > 0);
  int line = 0;
  QString source;
  LatexSyncTex::edit(&context, dir.path(), pdf, page, point,
                     [&](QString path, int result, QString failure) {
                       source = path;
                       line = result;
                       error = failure;
                     });
  QTRY_VERIFY(line || !error.isEmpty());
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QCOMPARE(source, QFileInfo(chapter).canonicalFilePath());
  QCOMPARE(line, 2);
}

QTEST_GUILESS_MAIN(TestLatexSyncTex)
#include "test_latexsynctex.moc"
