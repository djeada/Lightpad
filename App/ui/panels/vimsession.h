#ifndef VIMSESSION_H
#define VIMSESSION_H

#include "terminal.h"

// A separate window keeps project switches, builds and terminal resets from
// replacing an editor that may still have unsaved buffers.
class VimSession final : public Terminal {
  Q_OBJECT

public:
  VimSession(QWidget *parent, const QString &directory,
             const ShellProfile &editor);

  static bool confirmStop(QWidget *parent);

protected:
  void closeEvent(QCloseEvent *event) override;
};

#endif
