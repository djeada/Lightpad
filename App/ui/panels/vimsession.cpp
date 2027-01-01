#include "vimsession.h"

#include "../dialogs/themedmessagebox.h"
#include <QCloseEvent>

VimSession::VimSession(QWidget *parent, const QString &directory,
                       const ShellProfile &editor)
    : Terminal(parent, directory, editor) {
  setWindowFlag(Qt::Window);
  setAttribute(Qt::WA_DeleteOnClose);
  resize(1000, 680);
  connect(
      this, &Terminal::shellFinished, this,
      [this](int code) {
        // Keep diagnostics visible when startup or the editor itself failed.
        if (code == 0)
          close();
      },
      Qt::QueuedConnection);
}

bool VimSession::closeAll(QWidget *parent) {
  bool running = false;
  for (const auto *session : parent->findChildren<VimSession *>())
    running |= session->isRunning();
  if (running &&
      ThemedMessageBox::question(
          parent, tr("Quit Lightpad?"),
          tr("Quitting will stop all Vim and Neovim sessions in this window "
             "and discard their unsaved buffers. Quit anyway?")) !=
          ThemedMessageBox::Yes)
    return false;

  // A session can exit while the confirmation runs its own event loop.
  // The main window may only be hidden on close, so release the PTYs too.
  for (auto *session : parent->findChildren<VimSession *>())
    session->deleteLater();
  return true;
}

void VimSession::closeEvent(QCloseEvent *event) {
  if (isRunning() &&
      ThemedMessageBox::question(
          this, tr("End editor session?"),
          tr("Closing will stop the editor and discard its unsaved buffers. "
             "Choose No to return and save with :wqa.")) !=
          ThemedMessageBox::Yes) {
    event->ignore();
    return;
  }
  Terminal::closeEvent(event);
}
