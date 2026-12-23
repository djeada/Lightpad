#include "settingsmanager.h"
#include "../core/logging/logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSaveFile>
#include <QStandardPaths>
#include <functional>

SettingsManager &SettingsManager::instance() {
  static SettingsManager instance;
  return instance;
}

SettingsManager::SettingsManager() : QObject(nullptr), m_dirty(false) {
  initializeDefaults();
}

void SettingsManager::initializeDefaults() {

  m_defaults["fontFamily"] = "Ubuntu Mono";
  m_defaults["fontSize"] = 12;
  m_defaults["fontWeight"] = static_cast<int>(QFont::Normal);
  m_defaults["fontItalic"] = false;

  m_defaults["autoIndent"] = true;
  m_defaults["showLineNumberArea"] = true;
  m_defaults["lineHighlighted"] = true;
  m_defaults["matchingBracketsHighlighted"] = true;
  m_defaults["inlineBlameEnabled"] = false;
  m_defaults["tabWidth"] = 4;
  m_defaults["insertSpaces"] = true;
  m_defaults["trimTrailingWhitespace"] = false;
  m_defaults["insertFinalNewline"] = false;
  m_defaults["autoSaveFiles"] = true;

  QJsonObject themeDefaults;
  themeDefaults["backgroundColor"] = "#0e1116";
  themeDefaults["foregroundColor"] = "#e6edf3";
  themeDefaults["highlightColor"] = "#1a2230";
  themeDefaults["lineNumberAreaColor"] = "#0c1016";
  themeDefaults["keywordFormat_0"] = "#7ee787";
  themeDefaults["keywordFormat_1"] = "#f2cc60";
  themeDefaults["keywordFormat_2"] = "#58a6ff";
  m_defaults["theme"] = themeDefaults;

  m_defaults["settingsVersion"] = SETTINGS_VERSION;

  m_defaults["lastProjectPath"] = "";
  m_defaults["openTabs"] = QJsonArray();
  m_defaults["currentFilePositions"] = QJsonObject();
  m_defaults["treeStateByRoot"] = QJsonObject();
  m_defaults["showExplorer"] = true;
  m_defaults["showMinimap"] = true;
  m_defaults["showSourceControlDock"] = true;
  m_defaults["showDebugDock"] = false;
  m_defaults["showTerminalDock"] = false;
  m_defaults["showProblemsDock"] = false;
  m_defaults["showTestDock"] = false;
  m_defaults["showMarkdownPreviewDock"] = false;
  m_defaults["showLatexPreviewDock"] = false;
  m_defaults["currentFilePath"] = "";
  m_defaults["markdownPreviewFilePath"] = "";
  m_defaults["latexPreviewFilePath"] = "";
  m_defaults["mainWindowDockState"] = "";
  m_defaults["showFindReplacePanel"] = false;
  m_defaults["findReplaceOnlyFind"] = true;
  m_defaults["findReplaceGlobalMode"] = false;
  m_defaults["showPreferencesDialog"] = false;
  m_defaults["showRunConfigurationDialog"] = false;
  m_defaults["showFormatConfigurationDialog"] = false;
  m_defaults["showDebugConfigurationDialog"] = false;
  m_defaults["showShortcutsDialog"] = false;
  m_defaults["showCommandPalette"] = false;
  m_defaults["showGoToLineDialog"] = false;
  m_defaults["showGoToSymbolDialog"] = false;
  m_defaults["showFileQuickOpen"] = false;
  m_defaults["showRecentFilesDialog"] = false;

  QJsonObject diagnosticsDefaults;
  diagnosticsDefaults["enabled"] = true;
  diagnosticsDefaults["onType"] = true;
  diagnosticsDefaults["onSave"] = true;
  diagnosticsDefaults["debounceMs"] = 200;
  m_defaults["diagnostics"] = diagnosticsDefaults;

  QJsonObject languageServersDefaults;

  QJsonObject cppServer;
  cppServer["command"] = "clangd";
  cppServer["arguments"] = QJsonArray({"--background-index"});
  cppServer["environment"] = QJsonArray();
  cppServer["enabled"] = true;
  languageServersDefaults["cpp"] = cppServer;

  QJsonObject pyServer;
  pyServer["command"] = "basedpyright-langserver";
  pyServer["arguments"] = QJsonArray{"--stdio"};
  pyServer["environment"] = QJsonArray();
  pyServer["enabled"] = true;
  languageServersDefaults["py"] = pyServer;

  QJsonObject rustServer;
  rustServer["command"] = "rust-analyzer";
  rustServer["arguments"] = QJsonArray();
  rustServer["environment"] = QJsonArray();
  rustServer["enabled"] = true;
  languageServersDefaults["rust"] = rustServer;

  QJsonObject goServer;
  goServer["command"] = "gopls";
  goServer["arguments"] = QJsonArray({"serve"});
  goServer["environment"] = QJsonArray();
  goServer["enabled"] = true;
  languageServersDefaults["go"] = goServer;

  QJsonObject latexServer;
  latexServer["command"] = "texlab";
  latexServer["arguments"] = QJsonArray();
  latexServer["environment"] = QJsonArray();
  latexServer["enabled"] = true;
  languageServersDefaults["latex"] = latexServer;

  QJsonObject typescriptServer;
  typescriptServer["command"] = "typescript-language-server";
  typescriptServer["arguments"] = QJsonArray({"--stdio"});
  typescriptServer["environment"] = QJsonArray();
  typescriptServer["enabled"] = true;
  languageServersDefaults["js"] = typescriptServer;
  languageServersDefaults["ts"] = typescriptServer;

  m_defaults["languageServers"] = languageServersDefaults;

  m_settings = m_defaults;
}

QString SettingsManager::getSettingsDirectory() const {
  QString configPath =
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);

  if (configPath.isEmpty()) {

#ifdef Q_OS_WIN
    configPath = QDir::homePath() + "/AppData/Local/Lightpad";
#else
    configPath = QDir::homePath() + "/.config/lightpad";
#endif
  }

  return configPath;
}

QString SettingsManager::getSettingsFilePath() const {
  return getSettingsDirectory() + QDir::separator() + "settings.json";
}

bool SettingsManager::ensureSettingsDirectoryExists() {
  QString dirPath = getSettingsDirectory();
  QDir dir(dirPath);

  if (!dir.exists()) {
    if (!dir.mkpath(".")) {
      LOG_ERROR(
          QString("Failed to create settings directory: %1").arg(dirPath));
      return false;
    }
    LOG_INFO(QString("Created settings directory: %1").arg(dirPath));
  }

  return true;
}

bool SettingsManager::loadSettings() {
  QString filePath = getSettingsFilePath();

  if (!QFileInfo(filePath).exists()) {
    const QString oldPath =
        QDir(QCoreApplication::applicationDirPath()).filePath("settings.json");
    if (QFileInfo(oldPath).exists() &&
        QFileInfo(oldPath).absoluteFilePath() !=
            QFileInfo(filePath).absoluteFilePath()) {
      LOG_INFO("Found old settings file, attempting migration...");
      migrateFromOldPath(oldPath);
    }
  }

  QFile file(filePath);

  if (!file.exists()) {
    LOG_INFO("Settings file does not exist, using defaults");
    m_settings = m_defaults;
    m_loaded = true;
    emit settingsLoaded();
    return true;
  }

  if (!file.open(QIODevice::ReadOnly)) {
    LOG_ERROR(QString("Cannot open settings file: %1").arg(filePath));
    return false;
  }

  QByteArray data = file.readAll();
  file.close();

  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    LOG_ERROR(
        QString("Failed to parse settings: %1").arg(parseError.errorString()));
    const QString backupPath = filePath + ".bak";
    QFile::remove(backupPath);
    const bool backedUp = QFile::copy(filePath, backupPath);
    if (backedUp) {
      LOG_WARNING(
          QString("Backed up unreadable settings to: %1").arg(backupPath));
    } else {
      LOG_ERROR(QString("Could not back up unreadable settings; refusing to "
                        "overwrite %1")
                    .arg(filePath));
    }
    m_settings = m_defaults;
    m_loaded = backedUp;
    emit settingsLoaded();
    return false;
  }

  m_settings = doc.object();

  if (m_settings.value("fontWeight").isDouble()) {
    const int storedWeight = m_settings.value("fontWeight").toInt();
    const int weight = normalizeFontWeight(storedWeight);
    if (weight != storedWeight) {
      m_settings["fontWeight"] = weight;
      m_dirty = true;
    }
  }

  int version = m_settings.value("settingsVersion").toInt(0);
  if (version < SETTINGS_VERSION) {
    migrateSettings(version);
  }

  for (auto it = m_defaults.begin(); it != m_defaults.end(); ++it) {
    if (!m_settings.contains(it.key())) {
      m_settings[it.key()] = it.value();
    }
  }

  m_loaded = true;
  LOG_INFO(QString("Settings loaded from: %1").arg(filePath));
  emit settingsLoaded();
  return true;
}

bool SettingsManager::saveSettings() {

  if (!m_loaded && QFileInfo::exists(getSettingsFilePath())) {
    LOG_WARNING("Ignoring settings save requested before the existing settings "
                "file was read");
    return false;
  }

  if (!ensureSettingsDirectoryExists()) {
    return false;
  }

  QString filePath = getSettingsFilePath();
  QSaveFile file(filePath);

  if (!file.open(QIODevice::WriteOnly)) {
    LOG_ERROR(
        QString("Cannot open settings file for writing: %1").arg(filePath));
    return false;
  }

  m_settings["settingsVersion"] = SETTINGS_VERSION;

  QJsonDocument doc(m_settings);
  file.write(doc.toJson(QJsonDocument::Indented));
  if (!file.commit()) {
    LOG_ERROR(QString("Failed to write settings file: %1").arg(filePath));
    return false;
  }

  m_dirty = false;
  LOG_INFO(QString("Settings saved to: %1").arg(filePath));
  emit settingsSaved();
  return true;
}

QVariant SettingsManager::getValue(const QString &key,
                                   const QVariant &defaultValue) const {

  QStringList keys = key.split('.');
  QJsonValue value = m_settings;

  for (const QString &k : keys) {
    if (!value.isObject()) {
      return defaultValue;
    }
    value = value.toObject().value(k);
    if (value.isUndefined()) {
      return defaultValue;
    }
  }

  return value.toVariant();
}

void SettingsManager::setValue(const QString &key, const QVariant &value) {

  QStringList keys = key.split('.');

  if (keys.isEmpty()) {
    LOG_WARNING(QString("Attempted to set value with empty key"));
    return;
  }

  if (keys.size() == 1) {
    m_settings[key] = QJsonValue::fromVariant(value);
    m_dirty = true;
    emit settingChanged(key, value);
    return;
  }

  std::function<void(QJsonObject &, int)> setNested = [&](QJsonObject &obj,
                                                          int keyIndex) {
    if (keyIndex >= keys.size() - 1) {
      obj[keys[keyIndex]] = QJsonValue::fromVariant(value);
      return;
    }

    QString currentKey = keys[keyIndex];
    QJsonObject nested;

    if (obj.contains(currentKey) && obj.value(currentKey).isObject()) {
      nested = obj.value(currentKey).toObject();
    }

    setNested(nested, keyIndex + 1);
    obj[currentKey] = nested;
  };

  setNested(m_settings, 0);

  m_dirty = true;
  emit settingChanged(key, value);
}

bool SettingsManager::hasKey(const QString &key) const {
  QStringList keys = key.split('.');
  QJsonValue value = m_settings;

  for (const QString &k : keys) {
    if (!value.isObject()) {
      return false;
    }
    value = value.toObject().value(k);
    if (value.isUndefined()) {
      return false;
    }
  }

  return true;
}

void SettingsManager::resetToDefaults() {
  m_settings = m_defaults;
  m_dirty = true;
  LOG_INFO("Settings reset to defaults");
}

const QJsonObject &SettingsManager::getSettingsObject() const {
  return m_settings;
}

bool SettingsManager::migrateFromOldPath(const QString &oldPath) {
  QFile oldFile(oldPath);
  if (!oldFile.exists()) {
    return false;
  }

  if (!oldFile.open(QIODevice::ReadOnly)) {
    LOG_WARNING(QString("Cannot open old settings file: %1").arg(oldPath));
    return false;
  }

  QByteArray data = oldFile.readAll();
  oldFile.close();

  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

  if (parseError.error != QJsonParseError::NoError) {
    LOG_WARNING(QString("Failed to parse old settings: %1")
                    .arg(parseError.errorString()));
    return false;
  }

  m_settings = doc.object();

  if (saveSettings()) {
    LOG_INFO(QString("Successfully migrated settings from %1 to %2")
                 .arg(oldPath)
                 .arg(getSettingsFilePath()));
    return true;
  }

  return false;
}

void SettingsManager::migrateSettings(int fromVersion) {
  LOG_INFO(QString("Migrating settings from version %1 to %2")
               .arg(fromVersion)
               .arg(SETTINGS_VERSION));

  m_settings["settingsVersion"] = SETTINGS_VERSION;
  m_dirty = true;
}
