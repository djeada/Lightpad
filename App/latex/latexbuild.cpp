#include "latexbuild.h"
#include "latextools.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QStandardPaths>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace LatexBuild {

QString outputStem(const QString &mainFile, bool buildDirectory) {
  const QFileInfo file(mainFile);
  return file.absoluteDir().filePath((buildDirectory ? "build/" : "") +
                                     file.completeBaseName());
}

bool prepareOutputDirectory(const QString &mainFile) {
  QDir root = QFileInfo(mainFile).absoluteDir();
  if (QFileInfo(root, "build").isSymLink() || !root.mkpath("build") ||
      !root.cd("build"))
    return false;
  // TeX opens a separate .aux for each \include. It cannot create parents.
  for (const auto &path : LatexTools::auxiliaryDirectories(mainFile)) {
    QDir dir = root;
    for (const QString &part : path.split('/')) {
      if (part == ".." || QFileInfo(dir, part).isSymLink() ||
          !dir.mkpath(part) || !dir.cd(part))
        return false;
    }
  }
  return true;
}

bool hasPdf(const QString &path) {
  QFile pdf(path);
  if (!QFileInfo(path).isFile() || !pdf.open(QIODevice::ReadOnly) ||
      !pdf.read(5).startsWith("%PDF-"))
    return false;
  return pdf.seek(qMax<qint64>(0, pdf.size() - 1024)) &&
         pdf.readAll().trimmed().endsWith("%%EOF");
}

Plan plan(const QString &mainFile, const Options &options) {
  Plan result;
  const QFileInfo file(mainFile);
  if (!file.isFile() || !file.isReadable() ||
      file.completeBaseName().isEmpty()) {
    result.error = QString("Cannot read the main document %1.").arg(mainFile);
    return result;
  }
  const QString suffix = file.suffix().toLower();
  if (suffix == "sty" || suffix == "cls" || suffix == "bib") {
    result.error = "No main document found. Open the main .tex file or "
                   "specify it with % !TeX root = main.tex.";
    return result;
  }
  // Neither the executable nor additional flags may come from source text.
  static const QMap<QString, QString> modes = {{"pdflatex", "-pdf"},
                                               {"xelatex", "-pdfxe"},
                                               {"lualatex", "-pdflua"},
                                               {"latex", "-pdfps"}};
  const bool automatic = options.engine.isEmpty();
  QString engine =
      automatic ? LatexTools::programFor(mainFile) : options.engine;
  if (engine.isEmpty())
    engine = "pdflatex";
  const bool requiresMk =
      engine == "latexmk" || engine.startsWith("latexmk-") || engine == "latex";
  if (engine == "latexmk")
    engine = "pdflatex";
  else if (!automatic && engine.startsWith("latexmk-"))
    engine.remove(0, 8);

  if (!modes.contains(engine)) {
    result.error = QString("Unsupported TeX program '%1'. Choose an engine "
                           "or fix the program comment.")
                       .arg(engine);
    return result;
  }

  Command tex;
  const bool useMk =
      requiresMk ||
      (automatic && !QStandardPaths::findExecutable("latexmk").isEmpty());
  if (useMk) {
    tex.program = "latexmk";
    // A project .latexmkrc is executable Perl, even with shell escape off.
    tex.arguments << "-norc" << modes.value(engine);
  } else {
    tex.program = engine;
    if (automatic)
      result.notice =
          "latexmk was not found. Running one pass. Install latexmk "
          "for references, bibliographies and indexes.";
  }
  tex.arguments << "-synctex=1" << "-interaction=nonstopmode"
                << "-file-line-error" << "-halt-on-error"
                << (options.shellEscape ? "-shell-escape" : "-no-shell-escape");
  if (options.buildDirectory)
    tex.arguments << (useMk ? "-outdir=build" : "-output-directory=build");
  // A file name starting with '-' must never become an engine option.
  tex.arguments << "./" + file.fileName();
  result.commands.append(tex);
  if (options.glossaries) {
    Command glossary{"makeglossaries", {}};
    if (options.buildDirectory)
      glossary.arguments << "-d" << "build";
    // makeglossaries strips the last extension, even from a dotted stem.
    glossary.arguments << "./" + file.completeBaseName() + ".";
    result.commands.append(glossary);
    // On the first build the .gls may not be a known dependency yet.
    if (useMk)
      tex.arguments.insert(1, "-g");
    result.commands.append(tex);
  }
  return result;
}

Runner::Runner() {
  m_process.setProcessChannelMode(QProcess::MergedChannels);
  m_process.setStandardInputFile(QProcess::nullDevice());
#ifdef Q_OS_UNIX
  // latexmk starts other processes which can keep writing after it exits.
  m_process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
  connect(&m_process, &QProcess::readyReadStandardOutput, this,
          &Runner::readOutput);
  connect(&m_process, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
              emit finished(
                  QString("Failed to start %1: %2")
                      .arg(m_process.program(), m_process.errorString()));
          });
  connect(&m_process, &QProcess::finished, this,
          [this](int code, QProcess::ExitStatus status) {
            readOutput();
            if (m_stopped)
              emit finished("Build stopped.");
            else if (status != QProcess::NormalExit || code != 0)
              emit finished(QString("%1 failed (exit code %2).")
                                .arg(m_process.program())
                                .arg(code));
            else if (!m_commands.isEmpty())
              startNext();
            else
              emit finished({});
          });
}

Runner::~Runner() {
  m_process.disconnect(this);
  stop();
}

void Runner::start(const QString &folder, const QList<Command> &commands) {
  if (commands.isEmpty()) {
    emit finished(tr("No LaTeX command selected."));
    return;
  }
  m_stopped = false;
  m_commands = commands;
  m_process.setWorkingDirectory(folder);
  auto env = QProcessEnvironment::systemEnvironment();
  // Avoid line breaks in long file names in TeX diagnostics.
  env.insert("max_print_line", "10000");
  m_process.setProcessEnvironment(env);
  startNext();
}

void Runner::startNext() {
  m_lastOutput.clear();
  m_decoder.resetState();
  const Command command = m_commands.takeFirst();
  emit commandStarted(command.program + ' ' + command.arguments.join(' '));
  m_process.start(command.program, command.arguments);
}

void Runner::stop() {
  if (m_process.state() == QProcess::NotRunning)
    return;
  m_stopped = true;
#ifdef Q_OS_UNIX
  const auto pid = m_process.processId();
  if (pid > 1 && ::kill(-pid, SIGKILL) == 0)
    return;
#endif
  m_process.kill();
}

void Runner::readOutput() {
  const QString text = m_decoder(m_process.readAll());
  if (!text.isEmpty()) {
    m_lastOutput += text;
    if (m_lastOutput.size() > LogLimit)
      m_lastOutput.remove(0, m_lastOutput.size() - LogLimit);
    emit output(text);
  }
}

} // namespace LatexBuild
