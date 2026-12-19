#ifndef UISTYLEHELPER_H
#define UISTYLEHELPER_H

#include "../settings/theme.h"
#include "../theme/themedefinition.h"
#include <QColor>
#include <QString>
#include <QVector>

// What a style sheet needs from a theme. Both kinds of theme convert to it, so
// each helper below accepts either.
struct UiStyle {
  UiStyle(const Theme &theme);
  UiStyle(const ThemeDefinition &theme);

  ThemeColors c;
  int radius;
  qreal glow;
  qreal opacity;
  bool borders;
};

class UIStyleHelper {
public:
  enum class Tone { Neutral, Accent, Success, Warning, Error, Info };

  static QString panelStyle(const UiStyle &s, const QString &objectName);
  static QString popupDialogStyle(const UiStyle &s);
  static QString searchBoxStyle(const UiStyle &s);
  static QString resultListStyle(const UiStyle &s);
  static QString panelHeaderStyle(const UiStyle &s);
  static QString panelHeaderStyle(const UiStyle &s, const QString &objectName);
  static QString treeWidgetStyle(const UiStyle &s);
  static QString treeViewStyle(const UiStyle &s);
  static QString scrollBarStyle(const UiStyle &s);
  static QString contextMenuStyle(const UiStyle &s);
  static QString subduedLabelStyle(const UiStyle &s);
  static QString titleLabelStyle(const UiStyle &s);
  static QString comboBoxStyle(const UiStyle &s);
  static QString comboArrowImageRule(const QColor &color);

  static QString checkBoxStyle(const UiStyle &s);
  static QString formDialogStyle(const UiStyle &s);
  static QString groupBoxStyle(const UiStyle &s);
  static QString lineEditStyle(const UiStyle &s);
  static QString primaryButtonStyle(const UiStyle &s);
  static QString secondaryButtonStyle(const UiStyle &s);
  static QString breadcrumbButtonStyle(const UiStyle &s);
  static QString breadcrumbActiveButtonStyle(const UiStyle &s);
  static QString breadcrumbSeparatorStyle(const UiStyle &s);
  static QString infoLabelStyle(const UiStyle &s);
  static QString successInfoLabelStyle(const UiStyle &s);
  static QString errorInfoLabelStyle(const UiStyle &s);
  static QString tabWidgetStyle(const UiStyle &s);
  static QString tableWidgetStyle(const UiStyle &s);
  static QString plainTextEditStyle(const UiStyle &s);
  static QString spinBoxStyle(const UiStyle &s);
  static QString dangerButtonStyle(const UiStyle &s);
  static QString progressBarStyle(const UiStyle &s);
  static QString toolBarStyle(const UiStyle &s);
  static QString sectionLabelStyle(const UiStyle &s);
  static QString emptyStateStyle(const UiStyle &s);
  static QString iconButtonStyle(const UiStyle &s);
  static QString toneLabelStyle(const UiStyle &s, Tone tone);
  static QString badgeStyle(const UiStyle &s, Tone tone);
  static QString bannerStyle(const UiStyle &s, Tone tone);
  static QString cardStyle(const UiStyle &s,
                           const QString &objectName = QString());
  static QString headingStyle(const UiStyle &s, int pixelSize = 13);
  static QString listWidgetStyle(const UiStyle &s);
  static QColor mutedTextColor(const UiStyle &s);
  static QColor secondaryTextColor(const UiStyle &s);
  static QVector<QColor> seriesColors(const UiStyle &s);
  static QColor toneColor(const UiStyle &s, Tone tone);
  static QColor readableText(const UiStyle &s, const QColor &background,
                             const QColor &preferred = QColor());
};

#endif
