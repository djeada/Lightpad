#include "latexsynctex.h"
#include "latextools.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <memory>

namespace {
void query(QObject *context, const QString &rootFolder, const QStringList &args,
           std::function<void(QString, QString)> done) {
  auto *process = new QProcess(context);
  process->setWorkingDirectory(rootFolder);
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  auto env = QProcessEnvironment::systemEnvironment();
  // Without -x the CLI can still launch commands from these variables.
  env.remove("SYNCTEX_EDITOR");
  env.remove("SYNCTEX_VIEWER");
  env.insert("LC_ALL", "C");
  process->setProcessEnvironment(env);

  // Only the first result is needed. A single input line can produce a
  // long list of matches, so discard the rest as it arrives.
  auto output = std::make_shared<QByteArray>();
  QObject::connect(process, &QProcess::readyReadStandardOutput, process,
                   [process, output]() {
                     const auto chunk = process->readAllStandardOutput();
                     output->append(chunk.left(64 * 1024 - output->size()));
                   });
  auto *timeout = new QTimer(process);
  timeout->setSingleShot(true);
  QObject::connect(timeout, &QTimer::timeout, process, &QProcess::kill);
  QObject::connect(process, &QProcess::errorOccurred, context,
                   [process, done](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       process->deleteLater();
                       done({}, QObject::tr("Could not start synctex. Check "
                                            "your TeX installation."));
                     }
                   });
  QObject::connect(
      process, &QProcess::finished, context,
      [process, timeout, output, done](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (!timeout->isActive())
          done({}, QObject::tr("SyncTeX timed out."));
        else if (status != QProcess::NormalExit || code != 0)
          done({}, QObject::tr("SyncTeX failed. Rebuild the PDF."));
        else
          done(QString::fromUtf8(*output), {});
      });
  timeout->start(5000);
  process->start("synctex", args);
}

// SyncTeX can name installed packages and files outside the project. Resolve
// symlinks before checking the boundary, and return the checked path itself.
QString projectSource(const QString &folder, const QString &name) {
  if (folder.isEmpty() || name.isEmpty() || name.contains(QChar::Null))
    return {};
  const QString root = QDir(folder).canonicalPath();
  const QString path = QFileInfo(QDir(folder), name).canonicalFilePath();
  if (root.isEmpty() || path.isEmpty())
    return {};
  const QString relative = QDir(root).relativeFilePath(path);
  const QFileInfo file(path);
  if (QDir::isAbsolutePath(relative) || relative.startsWith("../") ||
      !file.isFile() || !file.isReadable() ||
      !LatexTools::isLatexFile(file.suffix()))
    return {};
  return path;
}
} // namespace

void LatexSyncTex::view(QObject *context, const QString &rootFolder,
                        const QString &pdf, const QString &source, int line,
                        std::function<void(int, QPointF, QString)> done) {
  const QString input = QString("%1:0:%2").arg(line).arg(source);
  query(context, rootFolder, {"view", "-i", input, "-o", pdf},
        [done](const QString &output, QString error) {
          // A line may have multiple matches. SyncTeX ranks the best first.
          static const QRegularExpression record(
              R"((?m)^Page:(\d+)\r?\nx:([^\r\n]+)\r?\ny:([^\r\n]+))");
          const auto match = record.match(output);
          const int page = match.captured(1).toInt();
          bool okX, okY;
          const double x = match.captured(2).toDouble(&okX);
          const double y = match.captured(3).toDouble(&okY);
          if (page > 0 && okX && okY && qIsFinite(x) && qIsFinite(y))
            return done(page, QPointF(x, y), {});
          if (error.isEmpty())
            error =
                QObject::tr("No SyncTeX match. Rebuild with SyncTeX enabled.");
          done(0, {}, error);
        });
}

void LatexSyncTex::edit(QObject *context, const QString &rootFolder,
                        const QString &pdf, int page, QPointF point,
                        std::function<void(QString, int, QString)> done) {
  const QString position = QString("%1:%2:%3:%4")
                               .arg(page)
                               .arg(point.x(), 0, 'f', 6)
                               .arg(point.y(), 0, 'f', 6)
                               .arg(pdf);
  query(context, rootFolder, {"edit", "-o", position},
        [rootFolder, done](const QString &output, QString error) {
          static const QRegularExpression record(
              R"((?m)^Input:([^\r\n]+)\r?\nLine:(\d+)\r?$)");
          const auto match = record.match(output);
          const int line = match.captured(2).toInt();
          const QString source = projectSource(rootFolder, match.captured(1));
          if (line > 0 && !source.isEmpty())
            return done(source, line, {});
          if (error.isEmpty())
            error = QObject::tr("No matching TeX source in this project.");
          done({}, 0, error);
        });
}
