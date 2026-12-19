#ifndef PYTHONENVIRONMENTDIALOG_H
#define PYTHONENVIRONMENTDIALOG_H

#include "styleddialog.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;
class PythonEnvironmentWidget;

class PythonEnvironmentDialog : public StyledDialog {
  Q_OBJECT

public:
  explicit PythonEnvironmentDialog(const QString &workspaceFolder,
                                   const QString &filePath, const Theme &theme,
                                   QWidget *parent = nullptr);

  using StyledDialog::applyTheme;
  void applyTheme(const Theme &theme) override;

signals:
  void configurationSaved();

private slots:
  void refreshDiagnostics();
  void saveConfiguration();

private:
  QString m_workspaceFolder;
  QString m_filePath;

  QList<QLabel *> m_titles;
  QLabel *m_contextLabel;
  PythonEnvironmentWidget *m_environmentWidget;
  QPlainTextEdit *m_detailsEdit;
  QPushButton *m_saveButton;
  QPushButton *m_closeButton;
};

#endif
