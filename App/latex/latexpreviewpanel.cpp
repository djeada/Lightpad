#include "latexpreviewpanel.h"
#include "../theme/colorcontrast.h"
#include "../ui/dialogs/themedmessagebox.h"
#include "latextools.h"
#include <QAction>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QMenu>
#include <QScrollBar>
#include <QToolButton>
#include <utility>

LatexPreviewPanel::LatexPreviewPanel(QWidget *parent) : QWidget(parent) {
  setupUi();
  m_buildTimer.setSingleShot(true);
  m_buildTimer.setInterval(500);
  connect(&m_buildTimer, &QTimer::timeout, this, &LatexPreviewPanel::build);
  connect(&m_runner, &LatexBuild::Runner::commandStarted, this,
          [this](const QString &command) { appendLog(command, "#888888"); });
  connect(&m_runner, &LatexBuild::Runner::output, this,
          [this](const QString &text) {
            QTextCursor cursor(m_logBrowser->document());
            cursor.movePosition(QTextCursor::End);
            cursor.insertText(text, QTextCharFormat());
            m_logBrowser->verticalScrollBar()->setValue(
                m_logBrowser->verticalScrollBar()->maximum());
          });
  connect(&m_runner, &LatexBuild::Runner::finished, this,
          &LatexPreviewPanel::onProcessFinished);
}

void LatexPreviewPanel::setupUi() {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  setupToolbar(layout);

  m_logBrowser = new QTextBrowser(this);
  m_logBrowser->setObjectName("latexPreviewLogBrowser");
  m_logBrowser->setOpenLinks(false);
  m_logBrowser->setReadOnly(true);
  m_logBrowser->document()->setMaximumBlockCount(10000);
  layout->addWidget(m_logBrowser, 1);

  layout->addWidget(m_statusLabel);
}

void LatexPreviewPanel::setupToolbar(QVBoxLayout *layout) {
  m_toolbar = new QToolBar(this);
  m_toolbar->setObjectName("latexPreviewToolbar");
  m_toolbar->setMovable(false);

  m_buildAction = m_toolbar->addAction(tr("Build"));
  m_buildAction->setObjectName("latexBuild");
  connect(m_buildAction, &QAction::triggered, this, [this]() {
    if (m_building)
      stop();
    else
      build();
  });

  m_cleanAction = m_toolbar->addAction(tr("Clean"));
  m_cleanAction->setToolTip(tr("Clean auxiliary files"));
  connect(m_cleanAction, &QAction::triggered, this, &LatexPreviewPanel::clean);

  m_openPdfAction = m_toolbar->addAction("Open PDF");
  m_openPdfAction->setObjectName("latexOpenPdf");
  m_openPdfAction->setToolTip("Show the result; it follows later builds");
  m_openPdfAction->setEnabled(false);
  connect(m_openPdfAction, &QAction::triggered, this,
          [this]() { emit openPdfRequested(pdfPath()); });

#ifdef HAVE_PDF_SUPPORT
  m_syncAction = m_toolbar->addAction(tr("SyncTeX"));
  m_syncAction->setObjectName("latexSync");
  m_syncAction->setToolTip(tr("Jump from the cursor to the PDF or from the "
                              "current PDF page to its source"));
  m_syncAction->setEnabled(false);
  connect(m_syncAction, &QAction::triggered, this,
          [this]() { emit syncRequested(pdfPath()); });
#endif
  layout->addWidget(m_toolbar);
  auto *settings = new QHBoxLayout;
  layout->addLayout(settings);

  m_engineCombo = new QComboBox(this);
  m_engineCombo->setObjectName("latexEngineCombo");
  m_engineCombo->addItem(tr("Auto"), "");
  m_engineCombo->addItem("latexmk", "latexmk");
  m_engineCombo->addItem("latexmk (XeLaTeX)", "latexmk-xelatex");
  m_engineCombo->addItem("latexmk (LuaLaTeX)", "latexmk-lualatex");
  m_engineCombo->addItem("latexmk (PS → PDF)", "latexmk-latex");
  for (const auto *engine : {"pdflatex", "xelatex", "lualatex"})
    m_engineCombo->addItem(engine, engine);
  m_engineCombo->setToolTip(tr("Auto follows the main file's program comment "
                               "and uses latexmk when installed"));
  settings->addWidget(m_engineCombo, 1);

  auto *options = new QToolButton(this);
  options->setText(tr("Options"));
  auto *menu = new QMenu(options);
  options->setMenu(menu);
  options->setPopupMode(QToolButton::InstantPopup);
  settings->addWidget(options);
  m_buildDirectory = menu->addAction(tr("Write output in build/"));
  m_buildDirectory->setObjectName("latexBuildDirectory");
  m_buildDirectory->setCheckable(true);
  connect(m_buildDirectory, &QAction::toggled, this,
          &LatexPreviewPanel::refreshOutput);
  m_glossaries = menu->addAction(tr("Run makeglossaries"));
  m_glossaries->setObjectName("latexGlossaries");
  m_glossaries->setCheckable(true);
  m_shellEscape = menu->addAction(tr("Allow shell escape…"));
  m_shellEscape->setObjectName("latexShellEscape");
  m_shellEscape->setCheckable(true);
  connect(m_shellEscape, &QAction::triggered, this, [this](bool checked) {
    if (!checked)
      return;
    m_shellEscape->setChecked(false);
    const QString document = m_filePath;
    if (ThemedMessageBox::question(
            this, tr("Allow shell escape?"),
            tr("Building %1 will allow TeX to run arbitrary commands on your "
               "computer, including during auto-build. Only allow this for "
               "a trusted project.")
                .arg(document.toHtmlEscaped())) == ThemedMessageBox::Yes &&
        document == m_filePath)
      m_shellEscape->setChecked(true);
  });

  m_autoBuildCheck = new QCheckBox(tr("Auto-build"), this);
  m_autoBuildCheck->setToolTip(tr("Automatically build on save"));
  connect(m_autoBuildCheck, &QCheckBox::toggled, this, [this](bool enabled) {
    if (!enabled) {
      m_buildTimer.stop();
      m_rebuild = false;
    }
  });
  settings->addWidget(m_autoBuildCheck);

  m_statusLabel = new QLabel(tr("Ready"), this);
  m_statusLabel->setObjectName("latexStatusLabel");
  m_statusLabel->setMargin(3);
}

void LatexPreviewPanel::setFilePath(const QString &filePath) {
  if (m_building) {
    if (filePath != m_sourcePath) {
      m_pendingSource = filePath;
      stop();
    }
    return;
  }
  m_buildTimer.stop();
  m_sourcePath = filePath;
  updateMainFile();
}

void LatexPreviewPanel::updateMainFile() {
  const QString main = LatexTools::mainFileFor(m_sourcePath, &m_rootError);
  if (m_filePath != main) {
    m_shellEscape->setChecked(false);
    m_filePath = main;
    m_basePath = main.isEmpty() ? QString() : QFileInfo(main).absolutePath();
    m_statusLabel->setText(tr("Ready"));
    m_logBrowser->clear();
  }
  refreshOutput();
}

QString LatexPreviewPanel::outputStem() const {
  return LatexBuild::outputStem(m_filePath, m_buildDirectory->isChecked());
}

QString LatexPreviewPanel::pdfPath() const { return outputStem() + ".pdf"; }

void LatexPreviewPanel::refreshOutput() {
  m_openPdfAction->setEnabled(!m_building && !m_filePath.isEmpty() &&
                              m_rootError.isEmpty() &&
                              LatexBuild::hasPdf(pdfPath()));
  if (m_syncAction)
    m_syncAction->setEnabled(m_openPdfAction->isEnabled());
}

bool LatexPreviewPanel::isLatexFile(const QString &extension) {
  return LatexTools::isLatexFile(extension);
}

void LatexPreviewPanel::setAutoBuild(bool enabled) {
  m_autoBuildCheck->setChecked(enabled);
}

void LatexPreviewPanel::setBuilding(bool building) {
  m_building = building;
  m_buildAction->setText(building ? tr("Stop") : tr("Build"));
  for (auto *action :
       {m_cleanAction, m_buildDirectory, m_glossaries, m_shellEscape})
    action->setEnabled(!building);
  m_engineCombo->setEnabled(!building);
  refreshOutput();
}

void LatexPreviewPanel::build() {
  if (m_building)
    return;
  if (m_filePath.isEmpty()) {
    appendLog("No file set for building.", "red");
    return;
  }

  m_buildTimer.stop();
  m_logBrowser->clear();
  m_saveFailed = false;
  m_saving = true;
  setBuilding(true);
  emit buildStarted();

  const QString previousFolder = m_basePath;
  emit aboutToBuild(previousFolder);
  // A chapter may now name a different main document.
  updateMainFile();
  if (!m_saveFailed && m_rootError.isEmpty() && previousFolder != m_basePath)
    emit aboutToBuild(m_basePath);
  m_saving = false;
  if (!m_pendingSource.isEmpty())
    return finish(tr("Build stopped."));
  if (m_saveFailed)
    return finish(tr("Could not save all LaTeX sources. Build cancelled."));
  if (!m_rootError.isEmpty())
    return finish(m_rootError);

  const LatexBuild::Options options{
      m_engineCombo->currentData().toString(), m_buildDirectory->isChecked(),
      m_glossaries->isChecked(), m_shellEscape->isChecked()};
  const auto plan = LatexBuild::plan(m_filePath, options);
  if (!plan.error.isEmpty())
    return finish(plan.error);
  if (options.buildDirectory && !LatexBuild::prepareOutputDirectory(m_filePath))
    return finish(tr("Cannot create a local build/ directory."));
  m_statusLabel->setText(tr("Building..."));
  appendLog(tr("Building %1").arg(m_filePath), "#888888");
  if (!plan.notice.isEmpty())
    appendLog(plan.notice, "#DAA520");
  m_previousPdfTime = QFileInfo(pdfPath()).lastModified();
  m_runner.start(m_basePath, plan.commands);
}

void LatexPreviewPanel::stop() {
  m_rebuild = false;
  m_buildTimer.stop();
  m_runner.stop();
}

void LatexPreviewPanel::clean() {
  if (m_building)
    return;
  if (m_filePath.isEmpty()) {
    appendLog("No file set for cleaning.", "red");
    return;
  }
  updateMainFile();
  if (!m_rootError.isEmpty()) {
    appendLog(m_rootError, "red");
    return;
  }
  if (m_buildDirectory->isChecked() &&
      QFileInfo(QDir(m_basePath), "build").isSymLink()) {
    appendLog(tr("Refusing to clean a linked output directory."), "red");
    return;
  }

  // Never glob, delete the PDF or discard a publisher-supplied .bbl.
  const QString stem = outputStem();
  int removed = 0;
  for (const auto *suffix :
       {".aux", ".log",         ".out",        ".toc", ".blg",
        ".fls", ".fdb_latexmk", ".synctex.gz", ".bcf", ".run.xml",
        ".idx", ".ilg",         ".ind",        ".glo", ".gls",
        ".glg", ".acn",         ".acr",        ".alg", ".lof",
        ".lot", ".nav",         ".snm",        ".vrb", ".xdv"}) {
    const QString path = stem + suffix;
    if (QFileInfo(path).isFile() && QFile::remove(path))
      ++removed;
  }
  appendLog(tr("Cleaned %1 auxiliary file(s).").arg(removed), "green");
  m_statusLabel->setText(tr("Cleaned"));
}

void LatexPreviewPanel::onProcessFinished(const QString &error) {
  QString log = m_runner.lastOutput();
  // latexmk's console includes obsolete warnings from earlier passes.
  // Its final .log also covers incremental builds with no console diagnostics.
  if (error.isEmpty()) {
    QFile finalLog(outputStem() + ".log");
    if (QFileInfo(finalLog).isFile() && finalLog.open(QIODevice::ReadOnly)) {
      finalLog.seek(qMax<qint64>(0, finalLog.size() - LatexBuild::LogLimit));
      log = QString::fromUtf8(finalLog.read(LatexBuild::LogLimit));
    }
  }
  const bool errors = reportDiagnostics(log);
  if (!error.isEmpty())
    return finish(error);
  if (errors)
    return finish(tr("TeX reported errors."));
  const bool upToDate = m_runner.lastOutput().contains("up-to-date");
  if (log.contains("No pages of output.") || !LatexBuild::hasPdf(pdfPath()) ||
      (!upToDate && QFileInfo(pdfPath()).lastModified() == m_previousPdfTime &&
       !m_runner.lastOutput().contains("Output written on ")))
    return finish(tr("No complete PDF was produced at %1.").arg(pdfPath()));
  finish({});
}

void LatexPreviewPanel::finish(const QString &error) {
  setBuilding(false);
  m_statusLabel->setText(error.isEmpty() ? tr("Build Succeeded")
                                         : tr("Build Failed"));
  appendLog(error.isEmpty() ? tr("Built %1").arg(pdfPath()) : error,
            error.isEmpty() ? "green" : "red");
  if (!m_pendingSource.isEmpty())
    setFilePath(std::exchange(m_pendingSource, {}));
  else if (m_rebuild && autoBuild())
    m_buildTimer.start();
  m_rebuild = false;
  emit buildFinished(error.isEmpty());
}

bool LatexPreviewPanel::reportDiagnostics(const QString &log) {
  const auto entries = LatexTools::parseLatexLog(log);

  QMap<QString, QList<LspDiagnostic>> diagnostics;
  diagnostics[m_filePath] = {};
  // Files of the TeX installation are nothing the user can fix.
  const auto sourceOf = [this](const QString &name) {
    const QString path =
        QDir::cleanPath(QDir(m_basePath).absoluteFilePath(name));
    return !name.isEmpty() && path.startsWith(m_basePath + '/') &&
                   QFileInfo(path).isFile()
               ? path
               : m_filePath;
  };
  bool hasErrors = false;

  for (const LatexLogEntry &entry : entries) {
    const QString file = sourceOf(entry.file);
    LspDiagnostic diag;
    diag.range.start.line = qMax(0, entry.lineNumber - 1);
    diag.range.start.character = 0;
    diag.range.end.line = qMax(0, entry.lineNumber - 1);
    diag.range.end.character = 0;
    diag.message = entry.message;
    diag.source = "latex";

    if (entry.severity == 1) {
      diag.severity = LspDiagnosticSeverity::Error;
      hasErrors = true;
      appendLog(QString("Error (%1, line %2): %3")
                    .arg(QDir(m_basePath).relativeFilePath(file))
                    .arg(entry.lineNumber)
                    .arg(entry.message),
                "red");
    } else if (entry.severity == 2) {
      diag.severity = LspDiagnosticSeverity::Warning;
      appendLog(QString("Warning (%1, line %2): %3")
                    .arg(QDir(m_basePath).relativeFilePath(file))
                    .arg(entry.lineNumber)
                    .arg(entry.message),
                "#DAA520");
    } else {
      diag.severity = LspDiagnosticSeverity::Information;
    }

    diagnostics[file].append(diag);
  }

  for (const QString &file : std::as_const(m_reportedFiles))
    if (!diagnostics.contains(file))
      emit diagnosticsReady(file, {});
  m_reportedFiles = diagnostics.keys();
  for (auto it = diagnostics.cbegin(); it != diagnostics.cend(); ++it)
    emit diagnosticsReady(it.key(), it.value());
  return hasErrors;
}

void LatexPreviewPanel::appendLog(const QString &text, const QString &color) {
  const QColor readable = ColorContrast::ensure(
      QColor(color), m_logBrowser->palette().color(QPalette::Base),
      ColorContrast::SecondaryTextRatio);
  QTextCharFormat format;
  format.setForeground(readable);
  QTextCursor cursor(m_logBrowser->document());
  cursor.movePosition(QTextCursor::End);
  if (!cursor.atBlockStart())
    cursor.insertBlock();
  cursor.insertText(text, format);
  cursor.insertBlock();

  QScrollBar *sb = m_logBrowser->verticalScrollBar();
  sb->setValue(sb->maximum());
}

void LatexPreviewPanel::onSourceSaved(const QString &path) {
  if (!autoBuild() || m_saving || m_filePath.isEmpty())
    return;
  const QFileInfo file(path);
  if (!isLatexFile(file.suffix()) ||
      (!file.absoluteFilePath().startsWith(m_basePath + '/') &&
       file.absoluteFilePath() != m_sourcePath))
    return;
  if (m_building)
    m_rebuild = true;
  else
    m_buildTimer.start();
}

void LatexPreviewPanel::updatePreview() { build(); }
