#include "latexpreviewpanel.h"
#include "../core/logging/logger.h"
#include "../theme/colorcontrast.h"
#include "latextools.h"
#include <QAction>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QScrollBar>

LatexPreviewPanel::LatexPreviewPanel(QWidget *parent)
    : QWidget(parent), m_logBrowser(nullptr), m_toolbar(nullptr),
      m_engineCombo(nullptr), m_statusLabel(nullptr), m_buildProcess(nullptr),
      m_autoBuild(false), m_building(false) {
  setupUi();
  m_buildTimer.setSingleShot(true);
  m_buildTimer.setInterval(500);
  connect(&m_buildTimer, &QTimer::timeout, this, &LatexPreviewPanel::build);
}

LatexPreviewPanel::~LatexPreviewPanel() {
  if (m_buildProcess) {
    m_buildProcess->disconnect();
    if (m_buildProcess->state() != QProcess::NotRunning) {
      m_buildProcess->kill();
      m_buildProcess->waitForFinished(3000);
    }
    delete m_buildProcess;
    m_buildProcess = nullptr;
  }
}

void LatexPreviewPanel::setupUi() {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  setupToolbar();
  layout->addWidget(m_toolbar);

  m_logBrowser = new QTextBrowser(this);
  m_logBrowser->setObjectName("latexPreviewLogBrowser");
  m_logBrowser->setOpenLinks(false);
  m_logBrowser->setReadOnly(true);
  layout->addWidget(m_logBrowser, 1);

  setLayout(layout);
}

void LatexPreviewPanel::setupToolbar() {
  m_toolbar = new QToolBar(this);
  m_toolbar->setObjectName("latexPreviewToolbar");
  m_toolbar->setMovable(false);

  QAction *buildAction = m_toolbar->addAction(QString::fromUtf8("▶ Build"));
  buildAction->setToolTip("Build LaTeX Document");
  connect(buildAction, &QAction::triggered, this, &LatexPreviewPanel::build);

  QAction *cleanAction = m_toolbar->addAction(QString::fromUtf8("🗑 Clean"));
  cleanAction->setToolTip("Clean Auxiliary Files");
  connect(cleanAction, &QAction::triggered, this, &LatexPreviewPanel::clean);

  m_openPdfAction = m_toolbar->addAction("Open PDF");
  m_openPdfAction->setObjectName("latexOpenPdf");
  m_openPdfAction->setToolTip("Show the result; it follows later builds");
  m_openPdfAction->setEnabled(false);
  connect(m_openPdfAction, &QAction::triggered, this,
          [this]() { emit openPdfRequested(pdfPath()); });

  m_toolbar->addSeparator();

  m_engineCombo = new QComboBox(this);
  m_engineCombo->setObjectName("latexEngineCombo");
  m_engineCombo->addItem("pdflatex");
  m_engineCombo->addItem("xelatex");
  m_engineCombo->addItem("lualatex");
  m_engineCombo->addItem("latexmk");
  m_engineCombo->setToolTip("Select LaTeX Engine");
  m_toolbar->addWidget(m_engineCombo);

  m_toolbar->addSeparator();

  m_statusLabel = new QLabel("Ready", this);
  m_statusLabel->setObjectName("latexStatusLabel");
  m_toolbar->addWidget(m_statusLabel);

  m_toolbar->addSeparator();

  auto *autoBuildCheck = new QCheckBox("Auto-build", this);
  autoBuildCheck->setToolTip("Automatically build on save");
  autoBuildCheck->setChecked(m_autoBuild);
  connect(autoBuildCheck, &QCheckBox::toggled, this,
          &LatexPreviewPanel::setAutoBuild);
  m_toolbar->addWidget(autoBuildCheck);
}

void LatexPreviewPanel::setFilePath(const QString &filePath) {
  m_sourcePath = filePath;
  updateMainFile();
}

void LatexPreviewPanel::updateMainFile() {
  m_filePath = LatexTools::mainFileFor(m_sourcePath);
  m_basePath = QFileInfo(m_filePath).absolutePath();
  m_openPdfAction->setEnabled(QFileInfo::exists(pdfPath()));
}

QString LatexPreviewPanel::pdfPath() const {
  return QDir(m_basePath)
      .filePath(QFileInfo(m_filePath).completeBaseName() + ".pdf");
}

bool LatexPreviewPanel::isLatexFile(const QString &extension) {
  return LatexTools::isLatexFile(extension);
}

void LatexPreviewPanel::setAutoBuild(bool enabled) { m_autoBuild = enabled; }

void LatexPreviewPanel::build() {
  if (m_building) {
    Logger::instance().warning("Build already in progress");
    return;
  }

  if (m_filePath.isEmpty()) {
    appendLog("No file set for building.", "red");
    return;
  }

  m_building = true;
  emit aboutToBuild(m_basePath);
  // The text written since the panel opened may name another main file.
  updateMainFile();
  m_buildLog.clear();
  m_logBrowser->clear();

  m_statusLabel->setText("Building...");
  emit buildStarted();

  appendLog(QString("Building %1 with %2...")
                .arg(QFileInfo(m_filePath).fileName(), selectedEngine()),
            "#888888");

  if (m_buildProcess) {
    m_buildProcess->disconnect();
    delete m_buildProcess;
  }

  m_buildProcess = new QProcess(this);
  m_buildProcess->setWorkingDirectory(m_basePath);
  m_buildProcess->setProcessChannelMode(QProcess::MergedChannels);
  // TeX breaks its lines at 79 characters otherwise, in the middle of names.
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("max_print_line", "10000");
  m_buildProcess->setProcessEnvironment(environment);

  connect(m_buildProcess,
          QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          &LatexPreviewPanel::onBuildProcessFinished);
  connect(m_buildProcess, &QProcess::readyReadStandardOutput, this,
          &LatexPreviewPanel::onBuildProcessOutput);
  connect(m_buildProcess, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart || !m_buildProcess)
              return;
            m_building = false;
            appendLog(QString("Failed to start %1: %2")
                          .arg(m_buildProcess->program(),
                               m_buildProcess->errorString()),
                      "red");
            m_statusLabel->setText("Build Failed");
            emit buildFinished(false);
          });

  QString engine = selectedEngine();
  QStringList args = engineArgs();

  Logger::instance().info(
      QString("Starting LaTeX build: %1 %2").arg(engine, args.join(" ")));

  m_buildProcess->start(engine, args);
}

void LatexPreviewPanel::clean() {
  if (m_filePath.isEmpty()) {
    appendLog("No file set for cleaning.", "red");
    return;
  }

  QFileInfo fi(m_filePath);
  QString baseName = fi.completeBaseName();
  QDir dir(m_basePath);

  QStringList extensions = {"aux", "log", "out",         "toc",       "bbl",
                            "blg", "fls", "fdb_latexmk", "synctex.gz"};

  int removed = 0;
  for (const QString &ext : extensions) {
    QString fileName = baseName + "." + ext;
    if (dir.exists(fileName)) {
      if (dir.remove(fileName)) {
        removed++;
      }
    }
  }

  appendLog(QString("Cleaned %1 auxiliary file(s).").arg(removed), "green");
  m_statusLabel->setText("Cleaned");
  Logger::instance().info(
      QString("Cleaned %1 auxiliary files for %2").arg(removed).arg(baseName));
}

void LatexPreviewPanel::onBuildProcessFinished(
    int exitCode, QProcess::ExitStatus exitStatus) {
  m_building = false;

  if (m_buildProcess) {
    QByteArray remaining = m_buildProcess->readAll();
    if (!remaining.isEmpty()) {
      m_buildLog += QString::fromUtf8(remaining);
      m_logBrowser->append(QString::fromUtf8(remaining));
    }
  }

  bool success = (exitStatus == QProcess::NormalExit && exitCode == 0);

  QList<LatexLogEntry> entries = LatexTools::parseLatexLog(m_buildLog);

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
  m_openPdfAction->setEnabled(QFileInfo::exists(pdfPath()));

  if (success && !hasErrors) {
    m_statusLabel->setText("Build Succeeded");
    appendLog("Build completed successfully.", "green");
  } else {
    m_statusLabel->setText("Build Failed");
    appendLog(QString("Build finished with exit code %1.").arg(exitCode),
              "red");
  }

  emit buildFinished(success && !hasErrors);

  Logger::instance().info(
      QString("LaTeX build finished: exit code %1, %2 diagnostic(s)")
          .arg(exitCode)
          .arg(diagnostics.size()));
}

void LatexPreviewPanel::onBuildProcessOutput() {
  if (!m_buildProcess)
    return;

  QByteArray data = m_buildProcess->readAll();
  QString text = QString::fromUtf8(data);
  m_buildLog += text;
  m_logBrowser->append(text);

  QScrollBar *sb = m_logBrowser->verticalScrollBar();
  sb->setValue(sb->maximum());
}

void LatexPreviewPanel::appendLog(const QString &text, const QString &color) {
  if (color.isEmpty()) {
    m_logBrowser->append(text);
  } else {
    const QColor readable = ColorContrast::ensure(
        QColor(color), m_logBrowser->palette().color(QPalette::Base),
        ColorContrast::SecondaryTextRatio);
    m_logBrowser->append(QString("<span style=\"color: %1;\">%2</span>")
                             .arg(readable.name(), text.toHtmlEscaped()));
  }

  QScrollBar *sb = m_logBrowser->verticalScrollBar();
  sb->setValue(sb->maximum());
}

QString LatexPreviewPanel::selectedEngine() const {
  if (m_engineCombo)
    return m_engineCombo->currentText();
  return "pdflatex";
}

QStringList LatexPreviewPanel::engineArgs() const {
  QStringList args;
  QString engine = selectedEngine();

  if (engine == "latexmk") {
    args << "-pdf" << "-interaction=nonstopmode" << "-file-line-error"
         << QFileInfo(m_filePath).fileName();
  } else {
    args << "-interaction=nonstopmode" << "-file-line-error"
         << QFileInfo(m_filePath).fileName();
  }

  return args;
}

void LatexPreviewPanel::onSourceSaved(const QString &path) {
  // The document usually includes other files of its folder.
  const QString folder = QFileInfo(m_filePath).absolutePath() + '/';
  if (m_autoBuild && !m_building && !m_filePath.isEmpty() &&
      QFileInfo(path).absoluteFilePath().startsWith(folder)) {
    m_buildTimer.start();
  }
}

void LatexPreviewPanel::updatePreview() { build(); }
