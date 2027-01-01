// Run the same workloads against each checkout. See the compact workflow
// for the build command. Timings are diagnostic, never pass criteria.
#include "core/editor/codefolding.h"
#include "core/editor/multicursor.h"
#include "core/io/fileopenguard.h"
#include "search/searchreplaceengine.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <cstdio>

template <class Operation>
void measure(const char *label, Operation run) {
  run();
  std::array<qint64, 9> times;
  for (auto &sample : times) {
    QElapsedTimer timer;
    timer.start();
    run();
    sample = timer.nsecsElapsed();
  }
  std::sort(times.begin(), times.end());
  std::printf("%s: %.3f ms\n", label, times[times.size() / 2] / 1e6);
}

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  const QByteArray lf = QByteArray("0123456789abcde\n").repeated(262144);
  const QByteArray crlf = QByteArray("0123456789abcde\r\n").repeated(262144);
  const auto decode = [&](const QByteArray &bytes) {
    FileOpenGuard::TextFormat format;
    if (FileOpenGuard::decodeText(bytes, &format).size() != lf.size())
      qFatal("Incorrect decoded length");
  };
  measure("Decode 262144 LF lines", [&] { decode(lf); });
  measure("Decode 262144 CRLF lines", [&] { decode(crlf); });

  SearchReplace::Request request;
  request.currentKey = "buffer";
  request.options.query = "a";
  request.options.replacement = "xyz";
  request.buffers.append({"buffer", {}, {}, {}, {}, true});
  request.buffers.first().content = QStringLiteral("ab").repeated(4096) + "\n";
  measure("Find 4096 hits on one line", [&] {
    if (SearchReplace::search(request).matchCount != 4096)
      qFatal("Incorrect match count");
  });

  request.buffers.first().content = QStringLiteral("a\n").repeated(10000);
  const auto hits = SearchReplace::search(request);
  measure("Replace 10000 hits with longer text", [&] {
    const auto changes = SearchReplace::selectedChanges(hits);
    if (changes.size() != 1 || changes.first().after.size() != 40000)
      qFatal("Incorrect replacement");
  });

  QTemporaryDir dir;
  if (!dir.isValid())
    qFatal("No temporary directory");
  QFile sparse(dir.filePath("sparse.txt"));
  const QByteArray source = QByteArray("some code here\n").repeated(65536) +
                            "needle\n";
  if (!sparse.open(QIODevice::WriteOnly) || sparse.write(source) != source.size())
    qFatal("Cannot write search fixture");
  sparse.close();
  ProjectSearch::Options search;
  search.rootPath = dir.path();
  search.mode = ProjectSearch::Mode::Contents;
  search.query = "needle";
  measure("Find one project hit after 65536 lines", [&] {
    const auto result = ProjectSearch::search(search);
    if (result.matches.size() != 1 || result.matches.first().line != 65537)
      qFatal("Incorrect line number");
  });

  for (int i = 0; i < 1000; ++i) {
    QFile file(dir.filePath(QStringLiteral("source%1.cpp").arg(i)));
    if (!file.open(QIODevice::WriteOnly))
      qFatal("Cannot create search fixture");
  }
  ProjectSearch::Options options;
  options.rootPath = dir.path();
  options.query = "source *.cpp";
  measure("Rank 1000 filenames", [&] {
    if (ProjectSearch::search(options).matches.size() != 1000)
      qFatal("Incorrect file count");
  });

  QTextDocument doc;
  doc.setPlainText(QStringLiteral("outer {\ninner {\nx;\n}\n}\n").repeated(400));
  CodeFoldingManager folding(&doc);
  measure("Fold 400 nested blocks to level one", [&] {
    folding.foldToLevel(1);
    if (folding.foldedBlocks().size() != 400)
      qFatal("Incorrect fold count");
  });

  QPlainTextEdit editor;
  editor.setPlainText(QString(4096, 'x'));
  MultiCursorHandler cursors(&editor);
  for (int i = 1; i < 4096; ++i) {
    QTextCursor cursor(editor.document());
    cursor.setPosition(i);
    cursors.extraCursorsRef().append(cursor);
  }
  measure("Reconcile 4096 cursor positions", [&] {
    cursors.applyToAllCursors([](QTextCursor &) {});
    if (cursors.cursorCount() != 4096)
      qFatal("Incorrect cursor count");
  });
}
