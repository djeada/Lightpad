#ifndef VIMSETUPDIALOG_H
#define VIMSETUPDIALOG_H

#include "../panels/vimprofile.h"
#include "styleddialog.h"

class VimSetupDialog : public StyledDialog {
  Q_OBJECT

public:
  explicit VimSetupDialog(QWidget *parent = nullptr);
  void selectEditor(bool neovim, const QString &error = {});

signals:
  void tryProfile(const ShellProfile &profile);
  void editLightpadVimrc();

private:
  struct Page {
    QVariantMap original;
    QLineEdit *binary;
    QLineEdit *startup;
    QLineEdit *appName;
    QListWidget *roots;
    QCheckBox *clean;
    void setProfile(const VimProfile &profile);
    VimProfile profile(bool neovim) const;
  };

  void addPage(bool neovim);
  void saveProfiles();
  Page m_pages[2];
  QTabWidget *m_tabs;
  QLabel *m_error;
};

#endif
