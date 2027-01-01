#include "vimprofile.h"
#include "../../settings/settingsmanager.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
QString tr(const char *text) {
  return QCoreApplication::translate("VimProfile", text);
}

QString expandHome(QString path) {
  path = QDir::fromNativeSeparators(path);
  if (path.startsWith("~/"))
    path.replace(0, 1, QDir::homePath());
  return path.isEmpty() ? path : QDir::cleanPath(path);
}

bool readable(const QFileInfo &info) {
  return info.isAbsolute() && info.isReadable() &&
         !info.filePath().contains(QChar::Null);
}
} // namespace

QString VimProfile::key() const { return neovim ? "nvim" : "vim"; }

VimProfile VimProfile::load(bool neovim) {
  VimProfile profile;
  profile.neovim = neovim;
  const auto values = SettingsManager::instance()
                          .getValue("vimProfiles." + profile.key())
                          .toMap();
  profile.executable = values.value("executable").toString();
  profile.startup = values.value("startup").toString();
  profile.appName = values.value("appName").toString();
  profile.pluginRoots = values.value("pluginRoots").toStringList();
  profile.clean = values.value("clean").toBool();
  return profile;
}

QVariantMap VimProfile::settings() const {
  return {{"executable", executable},
          {"startup", startup},
          {"appName", appName},
          {"pluginRoots", pluginRoots},
          {"clean", clean}};
}

QString VimProfile::defaultExecutable() const {
  QString command = neovim ? "nvim" : "vim";
#ifdef Q_OS_WIN
  command += ".exe";
#endif
  return command;
}

QString VimProfile::detectedExecutable() const {
  // Lightpad changes the process working directory when a project opens.
  // Never discover a binary via the project or a relative PATH entry.
  QStringList directories;
  for (const QString &path : qEnvironmentVariable("PATH").split(
           QDir::listSeparator(), Qt::SkipEmptyParts)) {
    if (QDir::isAbsolutePath(path))
      directories << path;
  }
  return directories.isEmpty()
             ? QString()
             : QStandardPaths::findExecutable(defaultExecutable(), directories);
}

QString VimProfile::prepare(ShellProfile &launch) const {
  launch = {};
  const QString program =
      executable.isEmpty() ? detectedExecutable() : expandHome(executable);
  QFileInfo binary(program);
  if (!readable(binary) || !binary.isFile() || !binary.isExecutable()
#ifdef Q_OS_WIN
      || binary.suffix().compare("exe", Qt::CaseInsensitive) != 0
#endif
  )
    return tr("Choose an executable file or install %1 on PATH.")
        .arg(defaultExecutable());

  ShellProfile result(neovim ? "Neovim" : "Vim", program);
  // Portable plugins can detect a Lightpad session on either platform.
  result.environment.insert("LIGHTPAD_EDITOR", key());
  if (clean) {
    result.arguments << "--clean";
    launch = result;
    return {};
  }

  if (neovim && !appName.isEmpty()) {
    static const QRegularExpression valid(R"(\A[\w.-]+\z)");
    if (appName == "." || appName == ".." || !valid.match(appName).hasMatch())
      return tr("Use a Neovim profile name such as nvim-work (letters, digits, "
                "dot, dash or underscore).");
    result.environment.insert("NVIM_APPNAME", appName);
  }

  QStringList roots = pluginRoots;
  QString init = expandHome(startup);
  if (!init.isEmpty()) {
    // File selection trusts that file only. Folder selection also enables
    // sibling modules, autoload scripts and packages before initialization.
    if (QFileInfo(init).isDir()) {
      const QStringList names = neovim
                                    ? QStringList{"init.lua", "init.vim"}
                                    : QStringList{"vimrc", ".vimrc", "_vimrc"};
      const QDir folder(init);
      const auto files =
          folder.entryList(names, QDir::Files | QDir::Hidden | QDir::Readable);
      if (files.size() != 1)
        return tr("Choose a folder containing exactly one of %1, or select a "
                  "specific startup file.")
            .arg(names.join(", "));
      roots.prepend(init);
      init = folder.filePath(files.first());
    }
    const QFileInfo file(init);
    if (!readable(file) || !file.isFile())
      return tr(
          "Choose a readable startup file or folder using its full path.");
    if (!neovim && file.suffix().compare("lua", Qt::CaseInsensitive) == 0)
      return tr(
          "Open init.lua with Neovim. Vim needs a Vimscript startup file.");
    if (!neovim)
      result.arguments << "-N";
    result.arguments << "-u" << init;
  }

  QStringList paths;
  for (const QString &root : roots) {
    const QString path = expandHome(root);
    const QFileInfo folder(path);
    if (!readable(folder) || !folder.isDir())
      return tr("Choose a readable plugin folder using its full path. Check "
                "%1.")
          .arg(root);
    // Vim expands wildcards and treats commas as separators in both options.
    // Never let one selected folder silently include unrelated code.
    static const QRegularExpression unsafe(R"([,$`?*\[\]{}\\\x00-\x1f])");
    if (path.contains(unsafe))
      return tr("Plugin folders cannot contain commas, dollar signs, "
                "backticks, wildcards, backslashes or control characters. "
                "Check %1.")
          .arg(root);
    if (!paths.contains(path))
      paths << path;
  }
  if (!paths.isEmpty()) {
    // Execute before init.lua / vimrc so require() and autoload work there.
    // Keep user text out of Ex syntax. Reverse insertion preserves list order.
    result.environment.insert("LIGHTPAD_VIM_ROOTS", paths.join('\n'));
    result.arguments
        << "--cmd"
        << R"vim(for g:lightpad_root in reverse(split($LIGHTPAD_VIM_ROOTS, "\n")))vim"
           " | if index(split(&runtimepath, ','), g:lightpad_root) < 0"
           " | let &runtimepath = g:lightpad_root . ',' . &runtimepath"
           " | endif"
           " | if isdirectory(g:lightpad_root . '/after') &&"
           " index(split(&runtimepath, ','), g:lightpad_root . '/after') < 0"
           " | let &runtimepath .= ',' . g:lightpad_root . '/after'"
           " | endif"
           " | if index(split(&packpath, ','), g:lightpad_root) < 0"
           " | let &packpath = g:lightpad_root . ',' . &packpath"
           " | endif | endfor | unlet g:lightpad_root";
  }

  launch = result;
  return {};
}
