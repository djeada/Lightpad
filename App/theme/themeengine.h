#ifndef THEMEENGINE_H
#define THEMEENGINE_H

#include "../settings/theme.h"
#include "themedefinition.h"
#include <QMap>
#include <QObject>
#include <QSet>
#include <QStringList>

class ThemeEngine : public QObject {
  Q_OBJECT
public:
  static ThemeEngine &instance();

  const ThemeDefinition &activeTheme() const;
  const ThemeDefinition &activeThemeSource() const;
  Theme classicTheme() const;

  void setActiveTheme(const QString &name);
  void setActiveTheme(const ThemeDefinition &theme);

  // False for an edited or unsaved theme: its name alone cannot restore it.
  bool isActiveThemeRegistered() const;

  QStringList availableThemes() const;
  ThemeDefinition themeByName(const QString &name) const;
  bool hasTheme(const QString &name) const;
  bool isBuiltinTheme(const QString &name) const;

  bool importTheme(const QString &filePath);
  bool exportTheme(const QString &name, const QString &filePath) const;

  void loadUserThemes();
  ThemeDefinition saveUserTheme(const ThemeDefinition &theme);
  bool deleteUserTheme(const QString &name);

  int animationDuration() const;
  qreal glowIntensity() const;
  qreal chromeOpacity() const;
  int borderRadius() const;
  bool panelBordersEnabled() const;

signals:
  void themeChanged(const ThemeDefinition &theme);

private:
  ThemeEngine();
  ~ThemeEngine() = default;
  ThemeEngine(const ThemeEngine &) = delete;
  ThemeEngine &operator=(const ThemeEngine &) = delete;

  void registerBuiltinThemes();
  QString userThemesDirectory() const;
  QString userThemeFilePath(const QString &name) const;
  QString makeUniqueCustomThemeName(const QString &baseName) const;

  void activate(const ThemeDefinition &theme);

  ThemeDefinition m_activeTheme;
  ThemeDefinition m_activeThemeSource;
  QMap<QString, ThemeDefinition> m_themes;
  QSet<QString> m_builtinThemes;
};

#endif
