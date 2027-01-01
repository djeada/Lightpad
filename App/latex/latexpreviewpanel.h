#ifndef LATEXPREVIEWPANEL_H
#define LATEXPREVIEWPANEL_H

#include "../lsp/lspclient.h"
#include "latexbuild.h"
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QLabel>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>

class LatexPreviewPanel : public QWidget {
  Q_OBJECT

public:
  explicit LatexPreviewPanel(QWidget *parent = nullptr);

  void setFilePath(const QString &filePath);
  QString filePath() const { return m_filePath; }
  QString sourcePath() const { return m_sourcePath; }
  QString basePath() const { return m_basePath; }

  static bool isLatexFile(const QString &extension);

  void setAutoBuild(bool enabled);
  bool autoBuild() const { return m_autoBuildCheck->isChecked(); }

public slots:
  void build();
  void clean();
  void stop();
  void reportSaveFailure() { m_saveFailed = true; }
  void onSourceSaved(const QString &path);
  void updatePreview();

signals:
  void buildStarted();
  void buildFinished(bool success);
  // An empty list clears what an earlier build reported for the file.
  void diagnosticsReady(const QString &filePath,
                        const QList<LspDiagnostic> &diagnostics);
  // Edits below this folder should reach the disk now.
  void aboutToBuild(const QString &folder);
  void syncRequested(const QString &pdfPath);
  void openPdfRequested(const QString &filePath);

private:
  void updateMainFile();
  void setupUi();
  void setupToolbar(QVBoxLayout *layout);
  void refreshOutput();
  void setBuilding(bool building);
  void finish(const QString &error);
  void onProcessFinished(const QString &error);
  bool reportDiagnostics(const QString &log);
  QString outputStem() const;
  QString pdfPath() const;
  void appendLog(const QString &text, const QString &color);

  QTextBrowser *m_logBrowser;
  QToolBar *m_toolbar;
  QComboBox *m_engineCombo;
  QLabel *m_statusLabel;
  QAction *m_syncAction = nullptr;
  QAction *m_buildAction;
  QAction *m_cleanAction;
  QAction *m_buildDirectory;
  QAction *m_glossaries;
  QAction *m_shellEscape;
  QCheckBox *m_autoBuildCheck;
  LatexBuild::Runner m_runner;
  QTimer m_buildTimer;
  QString m_sourcePath; // the file the panel was opened for
  QString m_filePath;   // the document it belongs to
  QString m_basePath;
  QStringList m_reportedFiles;
  QAction *m_openPdfAction = nullptr;
  QDateTime m_previousPdfTime;
  QString m_rootError;
  QString m_pendingSource;
  bool m_building = false;
  bool m_saving = false;
  bool m_saveFailed = false;
  bool m_rebuild = false;
};

#endif
