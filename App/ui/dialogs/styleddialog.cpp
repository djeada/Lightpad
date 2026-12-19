#include "styleddialog.h"
#include "../../theme/themeengine.h"
#include "../uistylehelper.h"
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QRadioButton>
#include <QTreeWidget>

namespace {
// Dialogs sit on chrome surfaces, not on the editor's.
Theme classicThemeFromDefinition(const ThemeDefinition &definition) {
  const ThemeColors &c = definition.colors;
  Theme theme = definition.toClassicTheme();
  theme.backgroundColor = c.surfaceBase;
  theme.foregroundColor = c.textPrimary;
  theme.highlightColor = c.editorSelection;
  theme.searchFormat = c.editorFindMatchActive;
  theme.singleLineCommentFormat = c.textSecondary;
  return theme;
}
} // namespace

StyledDialog::SemanticStyleCache buildSemanticStyles(const UiStyle &theme) {
  StyledDialog::SemanticStyleCache styles;
  styles.formDialog = UIStyleHelper::formDialogStyle(theme);
  styles.groupBox = UIStyleHelper::groupBoxStyle(theme);
  styles.lineEdit = UIStyleHelper::lineEditStyle(theme);
  styles.comboBox = UIStyleHelper::comboBoxStyle(theme);
  styles.checkBox = UIStyleHelper::checkBoxStyle(theme);
  styles.resultList = UIStyleHelper::listWidgetStyle(theme);
  styles.treeWidget = UIStyleHelper::treeWidgetStyle(theme);
  styles.secondaryButton = UIStyleHelper::secondaryButtonStyle(theme);
  styles.tableWidget = UIStyleHelper::tableWidgetStyle(theme);
  styles.plainTextEdit = UIStyleHelper::plainTextEditStyle(theme);
  styles.spinBox = UIStyleHelper::spinBoxStyle(theme);
  styles.tabWidget = UIStyleHelper::tabWidgetStyle(theme);
  styles.primaryButton = UIStyleHelper::primaryButtonStyle(theme);
  styles.dangerButton = UIStyleHelper::dangerButtonStyle(theme);
  styles.titleLabel = UIStyleHelper::titleLabelStyle(theme);
  styles.subduedLabel = UIStyleHelper::subduedLabelStyle(theme);
  styles.sectionLabel = UIStyleHelper::sectionLabelStyle(theme);
  styles.emptyState = UIStyleHelper::emptyStateStyle(theme);
  return styles;
}

StyledDialog::StyledDialog(QWidget *parent, Qt::WindowFlags flags)
    : QDialog(parent, flags), m_theme(classicThemeFromDefinition(
                                  ThemeEngine::instance().activeTheme())),
      m_semanticStyles(
          buildSemanticStyles(ThemeEngine::instance().activeTheme())) {
  connect(&ThemeEngine::instance(), &ThemeEngine::themeChanged, this,
          [this](const ThemeDefinition &theme) {
            if (isVisible()) {
              applyTheme(theme);
            } else {
              m_themeOutdated = true;
            }
          });
}

void StyledDialog::showEvent(QShowEvent *event) {
  if (m_themeOutdated) {
    applyTheme(ThemeEngine::instance().activeTheme());
  }
  preferPrimaryButton();
  QDialog::showEvent(event);
}

void StyledDialog::applyTheme(const Theme &theme) {
  m_theme = theme;
  m_semanticStyles = m_pendingDefinition
                         ? buildSemanticStyles(*m_pendingDefinition)
                         : buildSemanticStyles(theme);
  m_themeOutdated = false;
  applySemanticStyles();
}

void StyledDialog::applyTheme(const ThemeDefinition &theme) {
  m_pendingDefinition = &theme;
  applyTheme(classicThemeFromDefinition(theme));
  m_pendingDefinition = nullptr;
}

void StyledDialog::applySemanticStyles() {
  const SemanticStyleCache &s = m_semanticStyles;
  setStyleSheet(s.formDialog);

  for (auto *w : findChildren<QGroupBox *>())
    w->setStyleSheet(s.groupBox);
  for (auto *w : findChildren<QLineEdit *>()) {

    QWidget *owner = w->parentWidget();
    if (qobject_cast<QAbstractSpinBox *>(owner) ||
        qobject_cast<QComboBox *>(owner))
      continue;
    w->setStyleSheet(s.lineEdit);
  }
  for (auto *w : findChildren<QComboBox *>())
    w->setStyleSheet(s.comboBox);
  for (auto *w : findChildren<QCheckBox *>())
    w->setStyleSheet(s.checkBox);
  for (auto *w : findChildren<QRadioButton *>())
    w->setStyleSheet(s.checkBox);
  for (auto *w : findChildren<QListWidget *>())
    w->setStyleSheet(s.resultList);
  for (auto *w : findChildren<QTreeWidget *>())
    w->setStyleSheet(s.treeWidget);
  for (auto *w : findChildren<QPushButton *>())
    applyRole(w);
  for (auto *w : findChildren<QLabel *>())
    applyRole(w);
  for (auto *w : findChildren<QTableWidget *>())
    w->setStyleSheet(s.tableWidget);
  for (auto *w : findChildren<QPlainTextEdit *>())
    w->setStyleSheet(s.plainTextEdit);
  for (auto *w : findChildren<QTextEdit *>())
    w->setStyleSheet(s.plainTextEdit);
  for (auto *w : findChildren<QAbstractSpinBox *>())
    w->setStyleSheet(s.spinBox);
  for (auto *w : findChildren<QTabWidget *>())
    w->setStyleSheet(s.tabWidget);
}

// Enter belongs to the primary button rather than to whichever button was
// created first.
void StyledDialog::preferPrimaryButton() {
  const auto buttons = findChildren<QPushButton *>();
  QPushButton *primary = nullptr;
  for (QPushButton *button : buttons) {
    if (button->isDefault())
      return;
    if (!primary && button->property("uiRole") == "primary" &&
        button->autoDefault())
      primary = button;
  }
  if (primary)
    setKeyboardDefault(primary);
}

void StyledDialog::setKeyboardDefault(QPushButton *button) {
  for (QPushButton *candidate : findChildren<QPushButton *>()) {
    candidate->setAutoDefault(false);
    candidate->setDefault(false);
  }
  if (button) {
    button->setAutoDefault(true);
    button->setDefault(true);
  }
}

void StyledDialog::styleButton(QPushButton *button, const char *role) {
  if (!button)
    return;
  button->setProperty("uiRole", role);
  applyRole(button);
}

void StyledDialog::styleLabel(QLabel *label, const char *role,
                              UIStyleHelper::Tone tone) {
  if (!label)
    return;
  label->setProperty("uiRole", role);
  label->setProperty("uiTone", static_cast<int>(tone));
  applyRole(label);
}

void StyledDialog::applyRole(QPushButton *button) {
  const QString role = button->property("uiRole").toString();
  button->setStyleSheet(role == "primary"  ? m_semanticStyles.primaryButton
                        : role == "danger" ? m_semanticStyles.dangerButton
                                           : m_semanticStyles.secondaryButton);
}

void StyledDialog::applyRole(QLabel *label) {
  const QString role = label->property("uiRole").toString();
  const auto tone =
      static_cast<UIStyleHelper::Tone>(label->property("uiTone").toInt());
  if (role == "title")
    label->setStyleSheet(m_semanticStyles.titleLabel);
  else if (role == "subdued")
    label->setStyleSheet(m_semanticStyles.subduedLabel);
  else if (role == "section")
    label->setStyleSheet(m_semanticStyles.sectionLabel);
  else if (role == "empty")
    label->setStyleSheet(m_semanticStyles.emptyState);
  else if (role == "tone")
    label->setStyleSheet(UIStyleHelper::toneLabelStyle(m_theme, tone));
  else if (role == "badge")
    label->setStyleSheet(UIStyleHelper::badgeStyle(m_theme, tone));
}

void StyledDialog::stylePrimaryButton(QPushButton *button) {
  styleButton(button, "primary");
}

void StyledDialog::styleSecondaryButton(QPushButton *button) {
  styleButton(button, "secondary");
}

void StyledDialog::styleDangerButton(QPushButton *button) {
  styleButton(button, "danger");
}

void StyledDialog::styleTitleLabel(QLabel *label) {
  styleLabel(label, "title");
}

void StyledDialog::styleSubduedLabel(QLabel *label) {
  styleLabel(label, "subdued");
}

void StyledDialog::styleSectionLabel(QLabel *label) {
  styleLabel(label, "section");
}

void StyledDialog::styleEmptyState(QLabel *label) {
  styleLabel(label, "empty");
}

void StyledDialog::styleToneLabel(QLabel *label, UIStyleHelper::Tone tone) {
  styleLabel(label, "tone", tone);
}

void StyledDialog::styleBadge(QLabel *label, UIStyleHelper::Tone tone) {
  styleLabel(label, "badge", tone);
}
