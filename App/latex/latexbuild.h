#pragma once

#include <QList>
#include <QProcess>
#include <QStringDecoder>
#include <QStringList>

namespace LatexBuild {

// Retain the end of long transcripts where TeX writes its final diagnostics.
inline constexpr qsizetype LogLimit = 4 * 1024 * 1024;

struct Command {
  QString program;
  QStringList arguments;
};

struct Options {
  QString engine; // Empty selects the main file's program and prefers latexmk.
  bool buildDirectory = false;
  bool glossaries = false;
  bool shellEscape = false;
};

struct Plan {
  QList<Command> commands;
  QString error;
  QString notice;
};

Plan plan(const QString &mainFile, const Options &options);
QString outputStem(const QString &mainFile, bool buildDirectory);
bool hasPdf(const QString &path);
bool prepareOutputDirectory(const QString &mainFile);

// One build can have several tools, but only one completion and one stop.
class Runner : public QObject {
  Q_OBJECT

public:
  Runner();
  ~Runner() override;
  void start(const QString &folder, const QList<Command> &commands);
  void stop();
  QString lastOutput() const { return m_lastOutput; }

signals:
  void commandStarted(const QString &command);
  void output(const QString &text);
  void finished(const QString &error);

private:
  void startNext();
  void readOutput();
  QProcess m_process;
  QList<Command> m_commands;
  QStringDecoder m_decoder{QStringDecoder::Utf8};
  QString m_lastOutput;
  bool m_stopped = false;
};

} // namespace LatexBuild
