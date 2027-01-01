#include "shellprofile.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>

ShellProfileManager &ShellProfileManager::instance() {
  static ShellProfileManager manager;
  return manager;
}

ShellProfileManager::ShellProfileManager() { detectSystemShells(); }

void ShellProfileManager::detectSystemShells() {
  m_profiles.clear();
  m_defaultProfileName.clear();

#ifdef Q_OS_WIN

  QStringList pwshPaths = {"C:/Program Files/PowerShell/7/pwsh.exe",
                           "C:/Program Files (x86)/PowerShell/7/pwsh.exe"};

  for (const QString &path : pwshPaths) {
    if (QFile::exists(path)) {
      m_profiles.append(ShellProfile("PowerShell Core", path, {"-NoLogo"}));
      break;
    }
  }

  QString system32 =
      qEnvironmentVariable("SystemRoot", "C:\\Windows") + "\\System32";
  QString psPath = system32 + "\\WindowsPowerShell\\v1.0\\powershell.exe";
  if (QFile::exists(psPath)) {
    m_profiles.append(ShellProfile("Windows PowerShell", psPath, {"-NoLogo"}));
  }

  QString comspec = qEnvironmentVariable("COMSPEC", "cmd.exe");
  if (QFile::exists(comspec)) {
    m_profiles.append(ShellProfile("Command Prompt", comspec));
  }

  QStringList gitBashPaths = {"C:/Program Files/Git/bin/bash.exe",
                              "C:/Program Files (x86)/Git/bin/bash.exe"};

  for (const QString &path : gitBashPaths) {
    if (QFile::exists(path)) {
      m_profiles.append(ShellProfile("Git Bash", path, {"-i", "-l"}));
      break;
    }
  }

  QString wslPath = system32 + "\\wsl.exe";
  if (QFile::exists(wslPath)) {
    m_profiles.append(ShellProfile("WSL", wslPath));
  }

  if (!m_profiles.isEmpty()) {
    m_defaultProfileName = m_profiles.first().name;
  }

#else

  // Prefer the actual login shell, even when installed outside /bin or
  // /usr/bin. A system binary with the same basename may be a different
  // version (notably Bash on macOS).
  const QFileInfo login(qEnvironmentVariable("SHELL", "/bin/sh"));
  const QMap<QString, QString> names = {
      {"bash", "Bash"},      {"zsh", "Zsh"},   {"fish", "Fish"},
      {"sh", "POSIX Shell"}, {"tcsh", "TCSH"}, {"ksh", "Korn Shell"}};
  QSet<QString> added;
  auto addShell = [&](const QFileInfo &file) {
    const QString name = file.fileName();
    if (added.contains(name) || !file.isAbsolute() || !file.isFile() ||
        !file.isExecutable())
      return;

    added.insert(name);
    const QStringList args =
        names.contains(name) ? QStringList{"-i"} : QStringList{};
    m_profiles.append(
        ShellProfile(names.value(name, name), file.filePath(), args));
  };
  addShell(login);
  const QStringList directories = {"/bin/", "/usr/bin/", "/usr/local/bin/",
                                   "/opt/homebrew/bin/"};
  for (const auto &shell : {"bash", "zsh", "fish", "sh", "tcsh", "ksh"}) {
    for (const auto &dir : directories)
      addShell(QFileInfo(dir + shell));
  }
  if (!m_profiles.isEmpty())
    m_defaultProfileName = m_profiles.first().name;
#endif
}

QVector<ShellProfile> ShellProfileManager::availableProfiles() const {
  return m_profiles;
}

ShellProfile ShellProfileManager::defaultProfile() const {
  for (const ShellProfile &profile : m_profiles) {
    if (profile.name == m_defaultProfileName) {
      return profile;
    }
  }

  if (!m_profiles.isEmpty()) {
    return m_profiles.first();
  }

#ifdef Q_OS_WIN
  return ShellProfile("Command Prompt",
                      qEnvironmentVariable("COMSPEC", "cmd.exe"));
#else
  return ShellProfile("Shell", qEnvironmentVariable("SHELL", "/bin/sh"),
                      {"-i"});
#endif
}

ShellProfile ShellProfileManager::profileByName(const QString &name) const {
  for (const ShellProfile &profile : m_profiles) {
    if (profile.name == name) {
      return profile;
    }
  }
  return ShellProfile();
}

void ShellProfileManager::addProfile(const ShellProfile &profile) {
  if (!profile.isValid() || profile.name.trimmed().isEmpty()) {
    return;
  }

  removeProfile(profile.name);
  m_profiles.append(profile);
}

bool ShellProfileManager::removeProfile(const QString &name) {
  for (int i = 0; i < m_profiles.size(); ++i) {
    if (m_profiles[i].name == name) {
      m_profiles.remove(i);
      return true;
    }
  }
  return false;
}
