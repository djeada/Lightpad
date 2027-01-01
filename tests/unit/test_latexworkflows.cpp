#include "latex/latexpreviewpanel.h"
#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#ifdef HAVE_PDF_SUPPORT
#include <QImage>
#include <QPdfDocument>
#endif

namespace {
bool writeFile(const QString &path, const QByteArray &contents) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) &&
         file.write(contents) == contents.size();
}

void checkPdf(const QString &path, int pages, const QStringList &expected) {
  QProcess extract;
  extract.start("pdftotext", {"-layout", "-enc", "UTF-8", path, "-"});
  QVERIFY2(extract.waitForFinished(), qPrintable(extract.errorString()));
  QCOMPARE(extract.exitStatus(), QProcess::NormalExit);
  QVERIFY2(extract.exitCode() == 0, extract.readAllStandardError());
  const QString text = QString::fromUtf8(extract.readAllStandardOutput());
  QCOMPARE(text.count('\f'), pages);
  for (const QString &phrase : expected)
    QVERIFY2(text.simplified().contains(phrase), qPrintable(text));

#ifdef HAVE_PDF_SUPPORT
  QPdfDocument document(nullptr);
  QCOMPARE(document.load(path), QPdfDocument::Error::None);
  QCOMPARE(document.pageCount(), pages);
  for (int page = 0; page < pages; ++page) {
    const auto size = document.pagePointSize(page).toSize();
    const auto image =
        document.render(page, size.scaled(400, 400, Qt::KeepAspectRatio));
    QVERIFY(!image.isNull());
    bool hasInk = false;
    for (int y = 0; y < image.height() && !hasInk; ++y)
      for (int x = 0; x < image.width() && !hasInk; ++x)
        hasInk = image.pixel(x, y) != image.pixel(0, 0);
    QVERIFY2(hasInk, "Blank PDF page");
  }
#endif
}
} // namespace

class TestLatexWorkflows : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void build_data();
  void build();
};

void TestLatexWorkflows::initTestCase() {
  if (qgetenv("LIGHTPAD_TEST_TEX") != "1")
    QSKIP("Set LIGHTPAD_TEST_TEX=1 to run real TeX builds and pdftotext");
}

void TestLatexWorkflows::build_data() {
  QTest::addColumn<QByteArray>("source");
  QTest::addColumn<QStringList>("expected");
  QTest::addColumn<int>("pages");
  QTest::addColumn<QString>("artifact");

  QTest::newRow("chapter-bibtex-index-tikz")
      << QByteArray(R"(\documentclass{article}
\usepackage{amsmath,tikz,makeidx,hyperref}
\makeindex
\begin{document}
\tableofcontents
Please see Section~\ref{sec:intro} and \cite{ref}.
\input{chapters/intro}
\begin{tikzpicture}\draw[very thick,red](0,0) circle (1cm);\end{tikzpicture}
\begin{align}a &= b + c \\ d &= e\end{align}
\bibliographystyle{plain}
\bibliography{refs}
\printindex
\end{document}
)")
      << QStringList{"Please see Section 1 and [1].", "The Reference",
                     "Lightpad, 1"}
      << 2 << QString("ind");

  QTest::newRow("include-chapter-aux") << QByteArray(R"(\documentclass{article}
\begin{document}
\include{chapters/intro}
\end{document}
)") << QStringList{"A chapter with its own index entry."}
                                       << 1 << QString("aux");

  const QByteArray unicode = R"(\documentclass{article}
\usepackage{fontspec}
\setmainfont{Latin Modern Roman}
\begin{document}
\ifdefined\XeTeXversion XeTeX\else LuaTeX\fi: café
\end{document}
)";
  QTest::newRow("xelatex") << QByteArray("% !TeX program = xelatex\n") + unicode
                           << QStringList{"XeTeX: café"} << 1 << QString("xdv");
  QTest::newRow("lualatex")
      << QByteArray("% !TeX program = lualatex\n") + unicode
      << QStringList{"LuaTeX: café"} << 1 << QString("log");

  QTest::newRow("latex-dvips-ps2pdf") << QByteArray(R"(% !TeX program = latex
\documentclass{article}
\begin{document}PostScript route\end{document}
)") << QStringList{"PostScript route"} << 1
                                      << QString("ps");

  QTest::newRow("biber") << QByteArray(R"(\documentclass{article}
\usepackage[backend=biber]{biblatex}
\addbibresource{refs.bib}
\begin{document}
Please see \cite{ref}.
\printbibliography
\end{document}
)") << QStringList{"Please see [1].", "The Reference"}
                         << 1 << QString("bcf");

  QTest::newRow("glossary") << QByteArray(R"(\documentclass{article}
\usepackage{glossaries}
\makeglossaries
\newglossaryentry{test}{name=Lightpad, description={An editor}}
\begin{document}
Test \gls{test}.
\printglossaries
\end{document}
)") << QStringList{"Glossary", "An editor"}
                            << 1 << QString("gls");

  QTest::newRow("beamer-overlays") << QByteArray(R"(\documentclass{beamer}
\title{Lightpad}
\begin{document}
\frame{\titlepage}
\begin{frame}{Formula}
\[E = mc^2\]
\pause
Second overlay
\end{frame}
\end{document}
)") << QStringList{"Lightpad", "Formula", "Second overlay"}
                                   << 3 << QString("nav");
}

void TestLatexWorkflows::build() {
  QFETCH(QByteArray, source);
  QFETCH(QStringList, expected);
  QFETCH(int, pages);
  QFETCH(QString, artifact);

  QTemporaryDir project(QDir::temp().filePath("Lightpad project XXXXXX"));
  QVERIFY(project.isValid());
  const auto main = project.filePath("paper.v2.tex");
  QVERIFY(writeFile(main, source));
  if (source.contains("refs"))
    QVERIFY(writeFile(project.filePath("refs.bib"),
                      R"(@book{ref, title={The Reference}, author={Jane Author},
                         year={2026}, publisher={Publisher}})"));
  QString entry = main;
  if (source.contains("chapters/intro")) {
    QVERIFY(QDir(project.path()).mkdir("chapters"));
    entry = project.filePath("chapters/intro.tex");
    QVERIFY(writeFile(entry, R"(% !TeX root = ../paper.v2.tex
\section{Introduction}\label{sec:intro}
A chapter with its own index entry.\index{Lightpad}
)"));
  }

  LatexPreviewPanel panel;
  panel.setFilePath(entry);
  QCOMPARE(panel.filePath(), main);
  auto *buildDir = panel.findChild<QAction *>("latexBuildDirectory");
  auto *glossaries = panel.findChild<QAction *>("latexGlossaries");
  auto *log = panel.findChild<QTextBrowser *>("latexPreviewLogBrowser");
  QVERIFY(buildDir && glossaries && log);
  buildDir->setChecked(true);
  glossaries->setChecked(artifact == "gls");
  QSignalSpy finished(&panel, &LatexPreviewPanel::buildFinished);
  panel.build();
  QVERIFY2(!finished.isEmpty() || finished.wait(120000),
           qPrintable(log->toPlainText()));
  QCOMPARE(finished.count(), 1);
  QVERIFY2(finished.first().first().toBool(), qPrintable(log->toPlainText()));

  const auto stem = project.filePath("build/paper.v2.");
  QVERIFY(QFileInfo(stem + artifact).size() > 0);
  if (artifact == "aux")
    QVERIFY(QFileInfo(project.filePath("build/chapters/intro.aux")).size() > 0);
  QVERIFY(QFileInfo(stem + "synctex.gz").size() > 0);
  auto *openPdf = panel.findChild<QAction *>("latexOpenPdf");
  QVERIFY(openPdf && openPdf->isEnabled());
  QSignalSpy opened(&panel, &LatexPreviewPanel::openPdfRequested);
  openPdf->trigger();
  QCOMPARE(opened.count(), 1);
  const QString pdf = opened.first().first().toString();
  QCOMPARE(pdf, stem + "pdf");
  checkPdf(pdf, pages, expected);
}

QTEST_MAIN(TestLatexWorkflows)
#include "test_latexworkflows.moc"
