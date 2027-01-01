#ifndef VIMPROFILE_H
#define VIMPROFILE_H

#include "shellprofile.h"
#include <QVariantMap>

// User settings only. Opening a workspace must never select an executable,
// startup file or plugin directory.
struct VimProfile {
  bool neovim = false;
  QString executable;
  QString startup;
  QString appName;
  QStringList pluginRoots;
  bool clean = false;

  static VimProfile load(bool neovim);
  QString key() const;
  QVariantMap settings() const;
  QString defaultExecutable() const;
  QString detectedExecutable() const;
  // Returns an error and leaves the launch invalid on failure.
  QString prepare(ShellProfile &launch) const;
};

#endif
