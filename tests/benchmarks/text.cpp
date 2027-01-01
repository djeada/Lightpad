// Compare the same workloads against two checkouts. See the compact workflow
// for the Qt Core build command. Timings are diagnostic, never pass criteria.
#include "core/io/fileopenguard.h"
#include "search/searchreplaceengine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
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
  QCoreApplication app(argc, argv);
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
}
