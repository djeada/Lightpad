#ifndef GITDIALOG_H
#define GITDIALOG_H

#include "../gitui.h"
#include "styleddialog.h"

class GitIntegration;

class GitDialog : public StyledDialog {
public:
  explicit GitDialog(QWidget *parent = nullptr);
  using StyledDialog::applyTheme;
  void applyTheme(const Theme &theme) override;

protected:
  void showEvent(QShowEvent *event) override;
  void setGitDescription(const QString &description);
  void useGitHeading(QLabel *heading, QLabel *description = nullptr);
  // Shows why a git command failed at the bottom of the dialog.
  void showGitErrors(GitIntegration *git);

private:
  void prepareLayout();
  void setGitError(const QString &error);
  QLabel *m_gitHeading = nullptr;
  QLabel *m_gitDescription = nullptr;
  QString m_description;
  QLabel *m_gitError = nullptr;
};

#endif
