#include "vimsession.h"

#include "../dialogs/themedmessagebox.h"
#include <QCloseEvent>

VimSession::VimSession(QWidget *parent, const QString &directory,
                       const ShellProfile &editor)
    : Terminal(parent, directory, editor) {
  setWindowFlag(Qt::Window);
  setAttribute(Qt::WA_DeleteOnClose);
  resize(1000, 680);
  connect(this, &Terminal::shellFinished, this, [this](int code) {
    // Keep diagnostics visible when startup or the editor itself failed.
    if (code == 0)
      close();
  }, Qt::QueuedConnection);
}

bool VimSession::confirmStop(QWidget *parent) {
  return ThemedMessageBox::question(
             parent, tr("End editor session?"),
             tr("Closing will stop the running editor and discard any unsaved "
                "buffers. Choose No to return and save with :wqa.")) ==
         ThemedMessageBox::Yes;
}

void VimSession::closeEvent(QCloseEvent *event) {
  if (isRunning() && !confirmStop(this)) {
    event->ignore();
    return;
  }
  Terminal::closeEvent(event);
}
