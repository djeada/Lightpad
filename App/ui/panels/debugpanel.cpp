#include "debugpanel.h"
#include "../../dap/debugoutputfilter.h"
#include "../paneltypography.h"

#include "../../core/logging/logger.h"
#include "../../dap/debugadapterregistry.h"
#include "../../dap/debugsession.h"
#include "../../dap/debugsettings.h"
#include "../dialogs/breakpointeditordialog.h"
#include "../dialogs/styleddialog.h"
#include "debugconcurrencypanel.h"
#include "debugglyphs.h"
#include "debuggraphicspanel.h"
#include "debugvalueformatter.h"
#include "debugvalueinspector.h"

#include "../../theme/colorcontrast.h"
#include "../uimetrics.h"
#include "../uistylehelper.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <algorithm>
#include <functional>

namespace {
constexpr int MAX_DEBUG_CONSOLE_BLOCKS = 2000;
constexpr int MAX_DEBUG_CONSOLE_ENTRY_CHARS = 8192;
constexpr int MAX_EAGER_SCOPE_LOADS = 1;
constexpr int MAX_STACK_FRAMES_PER_REFRESH = 64;

QWidget *scrollableInspectorPage(QWidget *content, QWidget *parent) {
  auto *scroll = new QScrollArea(parent);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);

  scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
  scroll->setWidget(content);
  return scroll;
}

QString fillStyleTemplate(
    QString style,
    std::initializer_list<std::pair<const char *, QString>> replacements) {
  for (const auto &[key, value] : replacements) {
    style.replace(QString("{%1}").arg(QString::fromLatin1(key)), value);
  }
  return style;
}

class DebugTreeDelegate : public QStyledItemDelegate {
public:
  static constexpr int kRowInset = 3;
  static constexpr int kTextInsetLeft = 10;
  static constexpr int kTextInsetRight = 8;
  static constexpr int kHorizontalPadding =
      2 * kRowInset + kTextInsetLeft + kTextInsetRight;

  explicit DebugTreeDelegate(QObject *parent = nullptr)
      : QStyledItemDelegate(parent) {}

  static QRect contentRect(const QRect &itemRect) {
    return itemRect.adjusted(kRowInset + kTextInsetLeft, 1,
                             -(kRowInset + kTextInsetRight), -1);
  }

  void setTheme(const Theme &theme) {
    m_textColor = theme.foregroundColor;
    m_baseBackground = theme.backgroundColor;
    m_hoverBackground =
        ColorContrast::mix(theme.backgroundColor, theme.hoverColor, 0.6);
    m_selectedBackground = theme.accentSoftColor.isValid()
                               ? theme.accentSoftColor
                               : ColorContrast::mix(theme.backgroundColor,
                                                    theme.accentColor, 0.25);
    m_selectedBorder = theme.accentColor;
  }

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override {
    if (!painter) {
      return;
    }

    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    const bool isSelected = opt.state.testFlag(QStyle::State_Selected);
    const bool isHovered = opt.state.testFlag(QStyle::State_MouseOver);

    const QColor base = m_baseBackground.isValid()
                            ? m_baseBackground
                            : option.palette.color(QPalette::Base);
    const QColor hoverBg = m_hoverBackground.isValid()
                               ? m_hoverBackground
                               : option.palette.color(QPalette::AlternateBase);
    const QColor selectedBg =
        m_selectedBackground.isValid()
            ? m_selectedBackground
            : ColorContrast::mix(
                  base, option.palette.color(QPalette::Highlight), 0.3);
    const QColor selectedBorder =
        m_selectedBorder.isValid() ? m_selectedBorder
                                   : option.palette.color(QPalette::Highlight);

    const QVariant foreground = index.data(Qt::ForegroundRole);
    const bool hasItemColor = foreground.canConvert<QBrush>() &&
                              foreground.value<QBrush>().style() != Qt::NoBrush;
    QColor textColor = hasItemColor ? foreground.value<QBrush>().color()
                       : m_textColor.isValid()
                           ? m_textColor
                           : option.palette.color(QPalette::Text);

    QRect rowRect = opt.rect.adjusted(kRowInset, 1, -kRowInset, -1);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);

    QColor fill = base;
    if (isSelected || isHovered) {
      fill = isSelected ? selectedBg : hoverBg;
      painter->setPen(Qt::NoPen);
      painter->setBrush(fill);
      painter->drawRect(rowRect);

      if (isSelected) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(selectedBorder);
        painter->drawRect(
            QRect(rowRect.left(), rowRect.top(), 2, rowRect.height()));
      }
    }

    textColor = ColorContrast::ensure(
        textColor, ColorContrast::flatten(fill, base),
        hasItemColor ? ColorContrast::GlyphRatio : ColorContrast::TextRatio);

    opt.rect = contentRect(opt.rect);
    opt.state &= ~QStyle::State_HasFocus;
    opt.showDecorationSelected = false;
    opt.palette.setColor(QPalette::Highlight, Qt::transparent);
    opt.palette.setColor(QPalette::HighlightedText, textColor);
    opt.palette.setColor(QPalette::Text, textColor);

    QStyledItemDelegate::paint(painter, opt, index);
    painter->restore();
  }

  bool editorEvent(QEvent *event, QAbstractItemModel *model,
                   const QStyleOptionViewItem &option,
                   const QModelIndex &index) override {
    QStyleOptionViewItem adjusted(option);
    adjusted.rect = contentRect(option.rect);
    return QStyledItemDelegate::editorEvent(event, model, adjusted, index);
  }

  QSize sizeHint(const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override {
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(qMax(size.height(), 20));
    return size + QSize(kHorizontalPadding, 1);
  }

private:
  QColor m_textColor;
  QColor m_baseBackground;
  QColor m_hoverBackground;
  QColor m_selectedBackground;
  QColor m_selectedBorder;
};

QString debugStatusPillStyle(const Theme &theme, const QColor &surface) {
  const QString base =
      QStringLiteral("QLabel#debugStatusLabel { %1 padding: 3px 10px; }")
          .arg(UIStyleHelper::badgeStyle(theme, UIStyleHelper::Tone::Neutral));
  const auto pill = [&](const char *kind, const QColor &color) {
    const QColor fill = ColorContrast::mix(surface, color, 0.16);
    const QColor border = ColorContrast::mix(fill, color, 0.45);
    const QColor text = UIStyleHelper::readableText(theme, fill, color);
    return QStringLiteral("QLabel#debugStatusLabel[statusKind=\"%1\"] {"
                          "  background: %2;"
                          "  color: %3;"
                          "  border-color: %4;"
                          "}")
        .arg(QString::fromLatin1(kind), fill.name(), text.name(),
             border.name());
  };
  return base + pill("ready", theme.debugReadyColor) +
         pill("starting", theme.debugStartingColor) +
         pill("running", theme.debugRunningColor) +
         pill("paused", theme.debugPausedColor) +
         pill("error", theme.debugErrorColor);
}

void applyTreePalette(QTreeWidget *tree, const Theme &theme) {
  if (!tree) {
    return;
  }

  QPalette palette = tree->palette();
  palette.setColor(QPalette::Base, theme.backgroundColor);
  palette.setColor(QPalette::AlternateBase, theme.surfaceAltColor);
  palette.setColor(QPalette::Text, theme.foregroundColor);
  palette.setColor(QPalette::Highlight, theme.accentSoftColor);
  palette.setColor(QPalette::HighlightedText,
                   UIStyleHelper::readableText(theme, theme.accentSoftColor,
                                               theme.foregroundColor));
  tree->setPalette(palette);
}

// What the editor shows after a line for a variable: its value, but just the
// type for objects whose value is only an address
// ("<__main__.Account object at 0x7f...>" becomes "Account").
QString inlineValueText(const DapVariable &var) {
  static const QRegularExpression objectRepr(
      QStringLiteral("^<([\\w.]+) object at 0x[0-9a-fA-F]+>$"));
  const auto match = objectRepr.match(var.value.trimmed());
  if (match.hasMatch()) {
    return match.captured(1).section(QLatin1Char('.'), -1);
  }
  // NumPy wraps long arrays over lines; the one-line hint need not show that.
  return DebugValueFormatter::summary(
      var.value.startsWith(QLatin1String("array("))
          ? QString(var.value).remove(QLatin1String("\\n")).simplified()
          : DebugValueFormatter::withGLSymbol(var.name, var.type, var.value),
      96);
}

QList<QPair<QString, QString>> parseInfoLocalsOutput(const QString &raw) {
  QList<QPair<QString, QString>> entries;
  QString currentName;
  QString currentValue;

  const auto flush = [&]() {
    if (!currentName.isEmpty()) {
      entries.append({currentName, currentValue.trimmed()});
      currentName.clear();
      currentValue.clear();
    }
  };

  const QStringList lines = raw.split('\n');
  for (const QString &line : lines) {
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty()) {
      continue;
    }

    const int eqPos = line.indexOf('=');
    if (eqPos > 0) {
      const QString candidateName = line.left(eqPos).trimmed();
      if (!candidateName.isEmpty() && !candidateName.contains(' ')) {
        flush();
        currentName = candidateName;
        currentValue = line.mid(eqPos + 1).trimmed();
        continue;
      }
    }

    if (!currentName.isEmpty()) {
      if (!currentValue.isEmpty()) {
        currentValue += " ";
      }
      currentValue += trimmed;
    }
  }

  flush();
  return entries;
}
} // namespace

DebugPanel::DebugPanel(QWidget *parent)
    : QWidget(parent), m_dapClient(nullptr), m_currentThreadId(0),
      m_currentFrameId(-1), m_variablesNameColumnUserSized(false),
      m_variablesNameColumnAutofitting(false), m_stepInProgress(false),
      m_expectStopEvent(true), m_hasLastStopEvent(false),
      m_lastStoppedThreadId(0), m_lastStoppedReason(DapStoppedReason::Unknown),
      m_localsFallbackPending(false), m_localsFallbackFrameId(-1),
      m_localsFallbackScopeRef(0), m_localsFallbackRequestSeq(0),
      m_themeInitialized(false) {
  setupUI();
  updateToolbarState();
  auto &sessions = DebugSessionManager::instance();
  connect(&sessions, &DebugSessionManager::sessionsChanged, this,
          &DebugPanel::refreshProcessSelector);
  connect(&sessions, &DebugSessionManager::focusedSessionChanged, this,
          [this](const QString &id) {
            if (auto *session = DebugSessionManager::instance().session(id))
              setDapClient(session->client());
            refreshProcessSelector();
          });

  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointAdded,
          this, &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointRemoved,
          this, [this](int, const QString &, int) { refreshBreakpointList(); });
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointChanged,
          this, &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(), &BreakpointManager::breakpointsMoved,
          this, &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(),
          &BreakpointManager::functionBreakpointsChanged, this,
          &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(),
          &BreakpointManager::allBreakpointsCleared, this,
          &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(),
          &BreakpointManager::dataBreakpointsChanged, this,
          &DebugPanel::refreshBreakpointList);
  connect(&BreakpointManager::instance(),
          &BreakpointManager::exceptionBreakpointsChanged, this,
          &DebugPanel::refreshBreakpointList);

  refreshBreakpointList();

  connect(&WatchManager::instance(), &WatchManager::watchAdded, this,
          &DebugPanel::onWatchAdded);
  connect(&WatchManager::instance(), &WatchManager::watchRemoved, this,
          &DebugPanel::onWatchRemoved);
  connect(&WatchManager::instance(), &WatchManager::watchUpdated, this,
          &DebugPanel::onWatchUpdated);
  connect(&WatchManager::instance(), &WatchManager::watchChildrenReceived, this,
          &DebugPanel::onWatchChildrenReceived);
  connect(&WatchManager::instance(), &WatchManager::allWatchesCleared, this,
          [this]() {
            m_watchTree->clear();
            m_watchIdToItem.clear();
            m_watchChildRequests.clear();
            m_watchPreviewRequests.clear();
            updateSectionSummaries();
          });

  for (const WatchExpression &w : WatchManager::instance().allWatches()) {
    onWatchAdded(w);
  }
}

DebugPanel::~DebugPanel() {}

void DebugPanel::applyTheme(const Theme &theme) {
  m_theme = theme;
  m_themeInitialized = true;
  if (m_consoleValueInspector)
    m_consoleValueInspector->applyTheme(theme);
  if (m_concurrencyPanel)
    m_concurrencyPanel->applyTheme(theme);
  m_graphicsPanel->applyTheme(theme);
  if (m_processSelector)
    m_processSelector->setStyleSheet(UIStyleHelper::comboBoxStyle(theme));

  applyTransportIcons();

  const auto withAlpha = [](QColor color, int alpha) {
    color.setAlpha(alpha);
    return color;
  };

  QColor panelSurface = theme.backgroundColor;
  QColor toolbarShell = theme.surfaceColor;
  QColor shellSurface = theme.surfaceColor;
  QColor cardSurface = theme.surfaceColor;
  QColor recessedSurface = theme.backgroundColor;
  QColor inputSurface = theme.surfaceColor;
  QColor focusSurface = theme.accentSoftColor;
  const QColor fg = UIStyleHelper::readableText(theme, theme.backgroundColor,
                                                theme.foregroundColor);
  QColor subtleText = UIStyleHelper::secondaryTextColor(theme);
  QColor disabledText = UIStyleHelper::mutedTextColor(theme);
  QColor consoleSurface = theme.backgroundColor;
  QColor errorBg = withAlpha(theme.debugErrorColor, 36);
  QColor shellBorder = withAlpha(theme.borderColor, 115);
  QColor tabHover = withAlpha(theme.foregroundColor, 8);
  QColor tabSelected = withAlpha(theme.foregroundColor, 6);
  QColor tabSelectedBorder = withAlpha(theme.accentColor, 80);

  setStyleSheet(
      UIStyleHelper::panelStyle(theme, objectName()) +
      fillStyleTemplate(
          QStringLiteral(
              "QWidget#debugPanel, QWidget#debugPanelContent {"
              "  background: {panelBg};"
              "  color: {fg};"
              "}"
              "QWidget#debugToolbar {"
              "  background: transparent;"
              "  border: none;"
              "}"
              "QWidget#debugToolbarGroup {"
              "  background: transparent;"
              "  border: none;"
              "}"
              "QFrame#debugToolbarDivider {"
              "  background: {shellBorder};"
              "  min-width: 1px;"
              "  max-width: 1px;"
              "}"

              "QToolButton#debugToolbarButton, "
              "QToolButton#debugProgramIoButton {"
              "  color: {fg};"
              "  background: transparent;"
              "  border: 1px solid transparent;"
              "  border-radius: 3px;"
              "  padding: 5px 10px;"
              "  font-size: 12px;"
              "  font-weight: 500;"
              "  text-align: left;"
              "}"
              "QToolButton#debugToolbarButton:hover, "
              "QToolButton#debugProgramIoButton:hover {"
              "  background: {focusSurface};"
              "}"
              "QToolButton#debugProgramIoButton {"
              "  border-color: {shellBorder};"
              "}"
              "QToolButton#debugToolbarButton:pressed {"
              "  background: {accentSoft};"
              "}"
              "QToolButton#debugToolbarButton:disabled, "
              "QToolButton#debugProgramIoButton:disabled {"
              "  color: {disabledText};"
              "  background: transparent;"
              "  border-color: transparent;"
              "}"
              "QToolButton#debugToolbarButton[role=\"primary\"] {"
              "  background: {accentSoft};"
              "  color: {fg};"
              "  font-weight: 600;"
              "}"
              "QToolButton#debugToolbarButton[role=\"primary\"]:hover {"
              "  background: {tabSelected};"
              "  border-color: {tabSelectedBorder};"
              "}"
              "QToolButton#debugToolbarButton[role=\"primary\"]:disabled {"
              "  background: transparent;"
              "  color: {disabledText};"
              "  font-weight: 500;"
              "}"
              "QToolButton#debugToolbarButton[role=\"danger\"]:hover {"
              "  background: {errorBg};"
              "  border-color: {errorColor};"
              "}"
              "QWidget#debugInspectorShell {"
              "  background: {shellSurface};"
              "  border: none;"
              "  border-radius: 4px;"
              "}"
              "QWidget#debugPanel QLabel {"
              "  color: {fg};"
              "}"
              "QWidget#debugInspectorTabBar {"
              "  background: transparent;"
              "  border: none;"
              "  border-bottom: 1px solid {shellBorder};"
              "}"
              "QStackedWidget#debugInspectorStack {"
              "  background: transparent;"
              "  border: none;"
              "}"

              "QToolButton#debugInspectorTab {"
              "  color: {subtleText};"
              "  background: transparent;"
              "  border: none;"
              "  border-bottom: {tabIndicator}px solid transparent;"
              "  padding: 7px {tabPadH}px 6px {tabPadH}px;"
              "  margin: 0 {space}px 0 0;"
              "  font-size: 11px;"
              "  font-weight: 500;"
              "  text-align: left;"
              "}"
              "QToolButton#debugInspectorTab:hover {"
              "  color: {fg};"
              "  background: {tabHover};"
              "}"
              "QToolButton#debugInspectorTab:checked {"
              "  color: {fg};"
              "  background: transparent;"
              "  font-weight: 600;"
              "  border-bottom-color: {tabSelectedBorder};"
              "}"
              "QWidget#debugInspectorPage {"
              "  background: transparent;"
              "}"
              "QFrame#debugSectionCard {"
              "  background: transparent;"
              "  border: none;"
              "  border-radius: 0px;"
              "}"
              "QWidget#debugWatchContainer {"
              "  background: transparent;"
              "  border: none;"
              "}"
              "QToolButton#debugSectionAction {"
              "  color: {fg};"
              "  background: {inputSurface};"
              "  border: 1px solid {shellBorder};"
              "  border-radius: 3px;"
              "  padding: 3px 8px;"
              "  font-weight: 600;"
              "}"
              "QToolButton#debugSectionAction:hover {"
              "  background: {focusSurface};"
              "  border-color: {tabSelectedBorder};"
              "}"
              "QToolButton#debugSectionAction:pressed {"
              "  background: {accentSoft};"
              "}"
              "QLineEdit#debugWatchInput, QLineEdit#debugConsoleInput {"
              "  background: {inputSurface};"
              "  color: {fg};"
              "  border: 1px solid {shellBorder};"
              "  border-radius: 3px;"
              "  padding: 7px 10px;"
              "}"
              "QLineEdit#debugWatchInput:focus, "
              "QLineEdit#debugConsoleInput:focus {"
              "  background: {focusSurface};"
              "  border-color: {tabSelectedBorder};"
              "}"
              "QMenu {"
              "  background: {cardSurface};"
              "  color: {fg};"
              "  border: 1px solid {shellBorder};"
              "  padding: 6px;"
              "}"
              "QMenu::item {"
              "  padding: 6px 10px;"
              "  border-radius: 2px;"
              "}"
              "QMenu::item:selected {"
              "  background: {focusSurface};"
              "}"
              "QComboBox#debugThreadSelector {"
              "  min-height: 30px;"
              "  padding: 2px 10px;"
              "  border: 1px solid {shellBorder};"
              "  border-radius: 3px;"
              "  background: {inputSurface};"
              "  color: {fg};"
              "}"
              "QComboBox#debugThreadSelector:hover {"
              "  border-color: {tabSelectedBorder};"
              "}"
              "QComboBox#debugThreadSelector QAbstractItemView {"
              "  background: {shellSurface};"
              "  color: {fg};"
              "  border: 1px solid {shellBorder};"
              "  selection-background-color: {accentSoft};"
              "  selection-color: {fg};"
              "}"
              "QComboBox#debugThreadSelector::drop-down {"
              "  border: none;"
              "}"
              "QPlainTextEdit#debugConsoleOutput {"
              "  background: {consoleSurface};"
              "  color: {fg};"
              "  border: 1px solid {shellBorder};"
              "  border-radius: 0px;"
              "  selection-background-color: {accentSoft};"
              "  selection-color: {fg};"
              "  padding: 6px;"
              "  font-family: 'JetBrains Mono', 'Ubuntu Mono', monospace;"
              "  font-size: 12px;"
              "}"
              "QLineEdit#debugConsoleInput {"
              "  font-family: 'JetBrains Mono', 'Ubuntu Mono', monospace;"
              "  font-size: 12px;"
              "}"
              "QLineEdit#debugConsoleFind {"
              "  background: {inputSurface};"
              "  color: {fg};"
              "  border: 1px solid {shellBorder};"
              "  border-radius: 3px;"
              "  padding: 2px 8px;"
              "}"),
          {{"panelBg", panelSurface.name()},
           {"fg", fg.name()},
           {"disabledText", disabledText.name()},
           {"shellBorder", shellBorder.name(QColor::HexArgb)},
           {"shellSurface", shellSurface.name()},
           {"subtleText", subtleText.name()},
           {"tabHover", tabHover.name(QColor::HexArgb)},
           {"tabSelected", tabSelected.name(QColor::HexArgb)},
           {"tabSelectedBorder", tabSelectedBorder.name(QColor::HexArgb)},
           {"cardSurface", cardSurface.name()},
           {"inputSurface", inputSurface.name()},
           {"focusSurface", focusSurface.name()},
           {"accentSoft", theme.accentSoftColor.name()},
           {"accentColor", theme.accentColor.name()},
           {"consoleSurface", consoleSurface.name()},
           {"errorColor", theme.errorColor.name()},
           {"errorBg", errorBg.name(QColor::HexArgb)},
           {"tabPadH", QString::number(UiMetrics::TabPaddingH)},
           {"tabIndicator", QString::number(UiMetrics::TabIndicatorThickness)},
           {"space", QString::number(UiMetrics::SpaceMd)}}) +
      UIStyleHelper::panelHeaderStyle(theme, "debugToolbarShell") +
      debugStatusPillStyle(theme, toolbarShell));

  const QString treeStyle = fillStyleTemplate(
      QStringLiteral(

          "QTreeWidget {"
          "  background: {bg};"
          "  alternate-background-color: {altBg};"
          "  color: {fg};"
          "  border: none;"
          "  border-radius: 0px;"
          "  outline: none;"
          "  selection-background-color: {selectionBg};"
          "  selection-color: {fg};"
          "}"
          "QTreeWidget::item {"
          "  padding: 4px 8px;"
          "  margin: 0;"
          "  border-radius: 0px;"
          "}"
          "QTreeWidget::item:focus {"
          "  outline: none;"
          "}"
          "QTreeWidget::item:selected {"
          "  background: transparent;"
          "}"
          "QTreeWidget::item:hover:!selected {"
          "  background: transparent;"
          "}"
          "QTreeWidget::branch {"
          "  background: transparent;"
          "}"
          "QTreeWidget::branch:has-children:closed,"
          "QTreeWidget::branch:closed:has-children:has-siblings {"
          "  image: url(:/resources/icons/branch_closed.png);"
          "}"
          "QTreeWidget::branch:has-children:open,"
          "QTreeWidget::branch:open:has-children:has-siblings {"
          "  image: url(:/resources/icons/branch_open.png);"
          "}"
          "QTreeWidget::branch:selected {"
          "  background: transparent;"
          "}"
          "QHeaderView::section {"
          "  background: transparent;"
          "  color: {subtleText};"
          "  border: none;"
          "  padding: 5px 8px 4px 8px;"
          "  font-size: 10px;"
          "  font-weight: 600;"
          "}"),
      {{"bg", recessedSurface.name()},
       {"altBg", cardSurface.name()},
       {"fg", fg.name()},
       {"selectionBg", theme.accentSoftColor.name()},
       {"subtleText", subtleText.name()}});

  for (QTreeWidget *tree :
       {m_callStackTree, m_variablesTree, m_watchTree, m_breakpointsTree}) {
    if (!tree) {
      continue;
    }
    tree->setStyleSheet(treeStyle);
    if (tree->header()) {
      tree->header()->setMinimumSectionSize(20);
    }
    if (auto *delegate =
            dynamic_cast<DebugTreeDelegate *>(tree->itemDelegate())) {
      delegate->setTheme(theme);
    }
    applyTreePalette(tree, theme);
  }

  if (m_watchTree && m_watchTree->columnWidth(0) < 200) {
    m_watchTree->setColumnWidth(0, 240);
  }

  if (m_consoleOutput) {
    QPalette consolePalette = m_consoleOutput->palette();
    consolePalette.setColor(QPalette::Base, consoleSurface);
    consolePalette.setColor(QPalette::Text, fg);
    consolePalette.setColor(QPalette::Highlight, focusSurface);
    consolePalette.setColor(
        QPalette::HighlightedText,
        UIStyleHelper::readableText(theme, focusSurface, fg));
    m_consoleOutput->setPalette(consolePalette);
  }
  setContentFont(PanelTypography::contentFont(this));
}

void DebugPanel::setContentFont(const QFont &font) {
  PanelTypography::apply(this, font);
  applyTransportIcons();
  if (m_consoleWindow)
    PanelTypography::apply(m_consoleWindow, font);
  m_toolbarCompact = false;
  for (auto *button :
       m_toolbar->findChildren<QToolButton *>("debugToolbarButton"))
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_toolbarTextWidth = 0;
  updateToolbarDensity();
  if (auto *tabs = findChild<QScrollArea *>("debugInspectorTabScroll")) {
    m_inspectorTabBar->adjustSize();
    tabs->setFixedHeight(m_inspectorTabBar->sizeHint().height() +
                         tabs->horizontalScrollBar()->sizeHint().height() + 2);
  }
  fitVariablesNameColumn();
}

void DebugPanel::setupUI() {
  setObjectName("debugPanel");
  auto *outerLayout = new QVBoxLayout(this);
  outerLayout->setContentsMargins(0, 0, 0, 0);
  auto *content = new QWidget(this);
  content->setObjectName("debugPanelContent");
  auto *scroll = scrollableInspectorPage(content, this);
  scroll->setObjectName("debugPanelScroll");
  outerLayout->addWidget(scroll);
  QVBoxLayout *mainLayout = new QVBoxLayout(content);
  mainLayout->setContentsMargins(6, 6, 6, 6);
  mainLayout->setSpacing(4);

  setupToolbar();
  QWidget *toolbarShell = new QWidget(this);
  toolbarShell->setObjectName("debugToolbarShell");
  QHBoxLayout *toolbarShellLayout = new QHBoxLayout(toolbarShell);
  toolbarShellLayout->setContentsMargins(10, 4, 10, 4);
  toolbarShellLayout->setSpacing(0);
  toolbarShellLayout->addWidget(m_toolbar);
  mainLayout->addWidget(toolbarShell);

  m_inspectorShell = new QWidget(this);
  m_inspectorShell->setObjectName("debugInspectorShell");
  QVBoxLayout *inspectorLayout = new QVBoxLayout(m_inspectorShell);
  inspectorLayout->setContentsMargins(0, 0, 0, 0);
  inspectorLayout->setSpacing(0);

  m_inspectorTabBar = new QWidget(m_inspectorShell);
  m_inspectorTabBar->setObjectName("debugInspectorTabBar");
  QHBoxLayout *tabBarLayout = new QHBoxLayout(m_inspectorTabBar);
  tabBarLayout->setContentsMargins(12, 8, 12, 0);
  tabBarLayout->setSpacing(0);

  m_inspectorTabGroup = new QButtonGroup(this);
  m_inspectorTabGroup->setExclusive(true);

  setupVariables();
  setupWatches();
  setupCallStack();
  setupBreakpoints();

  QWidget *stackPage = createInspectorPage(m_callStackTree);
  QWidget *variablesPage = createInspectorPage(m_variablesTree);
  QWidget *watchesPage =
      createInspectorPage(m_watchTree->parentWidget(), nullptr, nullptr);

  QWidget *breakpointActions = new QWidget(this);
  QHBoxLayout *breakpointActionsLayout = new QHBoxLayout(breakpointActions);
  breakpointActionsLayout->setContentsMargins(0, 0, 0, 0);
  breakpointActionsLayout->setSpacing(6);

  m_addFunctionBreakpointButton = new QToolButton(breakpointActions);
  m_addFunctionBreakpointButton->setObjectName("debugSectionAction");
  m_addFunctionBreakpointButton->setText(tr("Function"));
  m_addFunctionBreakpointButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  connect(m_addFunctionBreakpointButton, &QToolButton::clicked, this, [this]() {
    bool ok = false;
    const QString functionName = QInputDialog::getText(
        this, tr("Function Breakpoint"), tr("Function name or symbol:"),
        QLineEdit::Normal, QString(), &ok);
    if (!ok || functionName.trimmed().isEmpty()) {
      return;
    }
    BreakpointManager::instance().addFunctionBreakpoint(functionName.trimmed());
  });
  breakpointActionsLayout->addWidget(m_addFunctionBreakpointButton);

  m_exceptionBreakpointsButton = new QToolButton(breakpointActions);
  m_exceptionBreakpointsButton->setObjectName("debugSectionAction");
  m_exceptionBreakpointsButton->setText(tr("Exceptions"));
  m_exceptionBreakpointsButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  m_exceptionBreakpointsButton->setPopupMode(QToolButton::InstantPopup);
  m_exceptionBreakpointsMenu = new QMenu(m_exceptionBreakpointsButton);
  connect(m_exceptionBreakpointsMenu, &QMenu::aboutToShow, this,
          &DebugPanel::rebuildExceptionBreakpointMenu);
  m_exceptionBreakpointsButton->setMenu(m_exceptionBreakpointsMenu);
  breakpointActionsLayout->addWidget(m_exceptionBreakpointsButton);
  breakpointActionsLayout->addStretch();

  QWidget *breakpointsPage =
      createInspectorPage(m_breakpointsTree, breakpointActions);

  setupConsole();
  m_consolePage =
      createInspectorPage(m_consoleContent, nullptr, nullptr, false);
  m_consolePage->layout()->setContentsMargins(6, 4, 6, 4);
  QWidget *consolePage = m_consolePage;

  for (QTreeWidget *tree :
       {m_callStackTree, m_variablesTree, m_watchTree, m_breakpointsTree}) {
    if (tree) {
      tree->viewport()->installEventFilter(this);
    }
  }

  m_inspectorStack = new QStackedWidget(m_inspectorShell);
  m_inspectorStack->setObjectName("debugInspectorStack");
  m_inspectorStack->addWidget(stackPage);
  m_inspectorStack->addWidget(variablesPage);
  m_inspectorStack->addWidget(watchesPage);
  m_inspectorStack->addWidget(breakpointsPage);
  m_inspectorStack->addWidget(consolePage);
  m_concurrencyPanel = new DebugConcurrencyPanel(this);
  m_inspectorStack->addWidget(
      scrollableInspectorPage(m_concurrencyPanel, m_inspectorStack));
  connect(m_concurrencyPanel, &DebugConcurrencyPanel::clientSelected, this,
          &DebugPanel::setDapClient);
  connect(m_concurrencyPanel, &DebugConcurrencyPanel::threadSelected, this,
          [this](DapClient *client, int thread) {
            setDapClient(client);
            if (!client->selectThread(thread))
              return;
            onContinued();
            m_currentThreadId = thread;
            client->getThreads();
            client->getStackTrace(thread, 0, MAX_STACK_FRAMES_PER_REFRESH);
          });
  connect(m_concurrencyPanel, &DebugConcurrencyPanel::watchRequested, this,
          [](const QString &expression) {
            WatchManager::instance().addWatch(expression);
          });

  m_graphicsPanel = new DebugGraphicsPanel(this);
  m_inspectorStack->addWidget(
      scrollableInspectorPage(m_graphicsPanel, m_inspectorStack));

  const QStringList tabLabels = {tr("Call Stack"), tr("Variables"),
                                 tr("Watches"),    tr("Breakpoints"),
                                 tr("Console"),    tr("Concurrency")};
  for (int i = 0; i < tabLabels.size(); ++i) {
    tabBarLayout->addWidget(createInspectorTabButton(tabLabels.at(i), i));
  }
  m_graphicsTab = createInspectorTabButton(tr("OpenGL"), tabLabels.size());
  m_graphicsTab->setToolTip(
      tr("Inspect C++ vertices, matrices and pixels at a breakpoint"));
  m_graphicsTab->hide();
  connect(m_graphicsPanel, &DebugGraphicsPanel::inputChosen, this, [this]() {
    setCurrentInspectorTab(m_inspectorTabGroup->id(m_graphicsTab));
  });
  tabBarLayout->addWidget(m_graphicsTab);
  tabBarLayout->addStretch(1);

  auto *tabScroll = new QScrollArea(m_inspectorShell);
  tabScroll->setObjectName("debugInspectorTabScroll");
  tabScroll->setFrameShape(QFrame::NoFrame);
  tabScroll->setWidgetResizable(true);
  tabScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  tabBarLayout->setSizeConstraint(QLayout::SetMinimumSize);
  tabScroll->setWidget(m_inspectorTabBar);
  inspectorLayout->addWidget(tabScroll);
  inspectorLayout->addWidget(m_inspectorStack, 1);
  mainLayout->addWidget(m_inspectorShell, 1);

  setCurrentInspectorTab(0);
  updateSectionSummaries();
}

QSize DebugPanel::sizeHint() const {
  const QSize hint = QWidget::sizeHint();

  return QSize(hint.width(), qMax(320, fontMetrics().height() * 14));
}

QToolButton *DebugPanel::createInspectorTabButton(const QString &label,
                                                  int index) {
  QToolButton *button = new QToolButton(m_inspectorTabBar);
  button->setObjectName("debugInspectorTab");
  button->setText(label);
  button->setCheckable(true);
  button->setAutoRaise(false);
  button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  button->setCursor(Qt::PointingHandCursor);
  m_inspectorTabGroup->addButton(button, index);
  m_inspectorTabButtons.append(button);
  connect(button, &QToolButton::clicked, this,
          [this, index]() { setCurrentInspectorTab(index); });
  return button;
}

QWidget *DebugPanel::createInspectorPage(QWidget *content,
                                         QWidget *headerActions,
                                         QWidget *footer, bool scrollable) {
  QWidget *pageHost = new QWidget(this);
  pageHost->setObjectName("debugInspectorPage");
  pageHost->setAttribute(Qt::WA_StyledBackground, true);

  QVBoxLayout *hostLayout = new QVBoxLayout(pageHost);
  hostLayout->setContentsMargins(12, 10, 12, 12);
  hostLayout->setSpacing(0);

  QFrame *card = new QFrame(pageHost);
  card->setObjectName("debugSectionCard");
  card->setFrameShape(QFrame::NoFrame);
  card->setAttribute(Qt::WA_StyledBackground, true);

  QVBoxLayout *layout = new QVBoxLayout(card);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(8);

  if (headerActions) {
    layout->addWidget(headerActions);
  }

  if (content) {
    layout->addWidget(content, 1);
  }

  if (footer) {
    layout->addWidget(footer);
  }

  hostLayout->addWidget(card, 1);
  return scrollable ? scrollableInspectorPage(pageHost, this) : pageHost;
}

void DebugPanel::setCurrentInspectorTab(int index) {
  if (!m_inspectorStack || index < 0 || index >= m_inspectorTabButtons.size())
    return;

  // Detaching the console removes its page, but leaves its tab in the strip.
  constexpr int console = 4;
  if (m_consoleWindow && index == console) {
    m_consoleWindow->showNormal();
    m_consoleWindow->raise();
    m_consoleWindow->activateWindow();
    index = m_inspectorStack->currentIndex();
    if (index >= console)
      ++index;
  }
  m_inspectorStack->setCurrentIndex(
      m_consoleWindow && index > console ? index - 1 : index);
  for (int i = 0; i < m_inspectorTabButtons.size(); ++i) {
    if (QToolButton *button = m_inspectorTabButtons.at(i)) {
      const QSignalBlocker blocker(button);
      button->setChecked(i == index);
      if (i == index) {
        if (auto *scroll = findChild<QScrollArea *>("debugInspectorTabScroll"))
          scroll->ensureWidgetVisible(button);
      }
    }
  }

  if (m_variablesTree && m_inspectorStack->currentWidget() &&
      m_inspectorStack->currentWidget()->isAncestorOf(m_variablesTree)) {
    QTimer::singleShot(0, this, [this]() { fitVariablesNameColumn(); });
  }
}

void DebugPanel::setInspectorTabLabel(int index, const QString &label) {
  if (index < 0 || index >= m_inspectorTabButtons.size()) {
    return;
  }
  if (QToolButton *button = m_inspectorTabButtons.at(index)) {
    button->setText(label);
  }
}

bool DebugPanel::requestHoverEvaluation(const QString &expression,
                                        const QPoint &globalPos,
                                        QWidget *anchor,
                                        const QRect &anchorRect) {
  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_stackFrames.isEmpty() || expression.trimmed().isEmpty()) {
    return false;
  }

  if (m_hoverRequestSeq > 0 && expression == m_hoverExpression) {
    return true;
  }

  m_hoverExpression = expression;
  m_hoverGlobalPos = globalPos;
  m_hoverAnchor = anchor;
  m_hoverAnchorRect = anchorRect;
  m_hoverRequestSeq = m_dapClient->evaluate(expression, m_currentFrameId,
                                            QStringLiteral("hover"));
  return m_hoverRequestSeq > 0;
}

QList<QAction *> DebugPanel::transportActions() const {
  QList<QAction *> actions;
  for (QAction *action :
       {m_continueAction, m_pauseAction, m_stepOverAction, m_stepIntoAction,
        m_stepOutAction, m_restartAction, m_stopAction}) {
    if (action) {
      actions.append(action);
    }
  }
  return actions;
}

void DebugPanel::setupToolbar() {
  m_toolbar = new QWidget(this);
  m_toolbar->setObjectName("debugToolbar");

  QHBoxLayout *toolbarLayout = new QHBoxLayout(m_toolbar);
  toolbarLayout->setContentsMargins(0, 0, 0, 0);
  toolbarLayout->setSpacing(UiMetrics::SpaceLg);

  const auto configureAction = [](QAction *action, const QString &toolTip,
                                  const QString &helpText) {
    if (!action) {
      return;
    }
    action->setToolTip(toolTip);
    action->setStatusTip(toolTip);
    action->setWhatsThis(helpText);
  };

  m_continueAction = new QAction(tr("Start"), this);
  m_continueAction->setShortcut(QKeySequence(Qt::Key_F5));
  configureAction(m_continueAction, tr("Start or continue debugging (F5)"),
                  tr("Starts a debug session when idle, or continues execution "
                     "when paused."));
  connect(m_continueAction, &QAction::triggered, this, &DebugPanel::onContinue);

  m_pauseAction = new QAction(tr("Pause"), this);
  m_pauseAction->setShortcut(QKeySequence(Qt::Key_F6));
  configureAction(
      m_pauseAction, tr("Pause execution (F6)"),
      tr("Interrupts a running debug session at the next safe point."));
  connect(m_pauseAction, &QAction::triggered, this, &DebugPanel::onPause);

  m_stepOverAction = new QAction(tr("Over"), this);
  m_stepOverAction->setShortcut(QKeySequence(Qt::Key_F10));
  configureAction(
      m_stepOverAction, tr("Step over current line (F10)"),
      tr("Executes the current line without entering called functions."));
  connect(m_stepOverAction, &QAction::triggered, this, &DebugPanel::onStepOver);

  m_stepIntoAction = new QAction(tr("Into"), this);
  m_stepIntoAction->setShortcut(QKeySequence(Qt::Key_F11));
  configureAction(
      m_stepIntoAction, tr("Step into function call (F11)"),
      tr("Advances into the function being called on the current line."));
  connect(m_stepIntoAction, &QAction::triggered, this, &DebugPanel::onStepInto);

  m_stepOutAction = new QAction(tr("Out"), this);
  m_stepOutAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F11));
  configureAction(m_stepOutAction,
                  tr("Step out of current function (Shift+F11)"),
                  tr("Runs until the current function returns to its caller."));
  connect(m_stepOutAction, &QAction::triggered, this, &DebugPanel::onStepOut);

  m_restartAction = new QAction(tr("Restart"), this);
  m_restartAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F5));
  configureAction(m_restartAction, tr("Restart debugging (Ctrl+Shift+F5)"),
                  tr("Stops and relaunches the current debug session."));
  connect(m_restartAction, &QAction::triggered, this, &DebugPanel::onRestart);

  m_stopAction = new QAction(tr("Stop"), this);
  m_stopAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
  configureAction(
      m_stopAction, tr("Stop debugging (Shift+F5)"),
      tr("Terminates debugging and clears the current debug context."));
  connect(m_stopAction, &QAction::triggered, this, &DebugPanel::onStop);

  QWidget *transportGroup = new QWidget(m_toolbar);
  transportGroup->setObjectName("debugToolbarGroup");
  QHBoxLayout *transportLayout = new QHBoxLayout(transportGroup);
  transportLayout->setContentsMargins(0, 0, 0, 0);
  transportLayout->setSpacing(UiMetrics::ToolbarGroupSpacing);
  transportLayout->addWidget(
      createToolbarButton(m_continueAction, QStringLiteral("primary")));
  transportLayout->addWidget(createToolbarButton(m_pauseAction));

  QWidget *stepGroup = new QWidget(m_toolbar);
  stepGroup->setObjectName("debugToolbarGroup");
  QHBoxLayout *stepLayout = new QHBoxLayout(stepGroup);
  stepLayout->setContentsMargins(0, 0, 0, 0);
  stepLayout->setSpacing(UiMetrics::ToolbarGroupSpacing);
  stepLayout->addWidget(createToolbarButton(m_stepOverAction));
  stepLayout->addWidget(createToolbarButton(m_stepIntoAction));
  stepLayout->addWidget(createToolbarButton(m_stepOutAction));

  QWidget *sessionGroup = new QWidget(m_toolbar);
  sessionGroup->setObjectName("debugToolbarGroup");
  QHBoxLayout *sessionLayout = new QHBoxLayout(sessionGroup);
  sessionLayout->setContentsMargins(0, 0, 0, 0);
  sessionLayout->setSpacing(UiMetrics::ToolbarGroupSpacing);
  sessionLayout->addWidget(createToolbarButton(m_restartAction));
  sessionLayout->addWidget(
      createToolbarButton(m_stopAction, QStringLiteral("danger")));

  m_threadSelector = new QComboBox(this);
  m_threadSelector->setObjectName("debugThreadSelector");
  m_threadSelector->setToolTip(tr("Select active thread"));
  m_threadSelector->setStatusTip(tr("Select active thread"));
  m_threadSelector->setMinimumContentsLength(8);
  m_threadSelector->setSizeAdjustPolicy(
      QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_threadSelector->setMaximumWidth(320);
  m_threadSelector->setPlaceholderText(tr("No threads"));
  m_threadSelector->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  m_threadSelector->setEnabled(false);
  // Only shown when there is a choice to make (several threads).
  m_threadSelector->setVisible(false);
  m_threadSelector->setCursor(Qt::PointingHandCursor);
  connect(m_threadSelector, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, &DebugPanel::onThreadSelected);

  m_debugStatusLabel = new QLabel(tr("Ready"), this);
  m_debugStatusLabel->setObjectName("debugStatusLabel");
  // One line, elided; it never wraps into a tall pill in a narrow panel.
  m_debugStatusLabel->setWordWrap(false);
  m_debugStatusLabel->setSizePolicy(QSizePolicy::Minimum,
                                    QSizePolicy::Preferred);
  m_debugStatusText = m_debugStatusLabel->text();

  m_debugStatusLabel->installEventFilter(this);
  m_debugStatusLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);

  QWidget *metaGroup = new QWidget(m_toolbar);
  metaGroup->setObjectName("debugToolbarGroup");
  QHBoxLayout *metaLayout = new QHBoxLayout(metaGroup);
  metaLayout->setContentsMargins(0, 0, 0, 0);
  metaLayout->setSpacing(10);
  m_processSelector = new QComboBox(metaGroup);
  m_processSelector->setObjectName("debugProcessSelector");
  m_processSelector->setToolTip(tr("Select the process/session for the stack, "
                                   "variables, watches and console"));
  m_processSelector->setMaximumWidth(260);
  m_processSelector->setPlaceholderText(tr("No process"));
  m_processSelector->setEnabled(false);
  // Only shown when several sessions (or child processes) run at once.
  m_processSelector->setVisible(false);
  connect(m_processSelector, QOverload<int>::of(&QComboBox::activated), this,
          [this](int index) {
            const QString id = m_processSelector->itemData(index).toString();
            if (auto *session = DebugSessionManager::instance().session(id)) {
              DebugSessionManager::instance().setFocusedSession(id);
              setDapClient(session->client());
            }
          });
  m_programIoButton = new QToolButton(metaGroup);
  m_programIoButton->setObjectName("debugProgramIoButton");
  m_programIoButton->setText(tr("Program I/O"));
  m_programIoButton->setToolTip(
      tr("Open the program's terminal to read its output and type input"));
  m_programIoButton->setCursor(Qt::PointingHandCursor);
  m_programIoButton->setEnabled(false);
  connect(m_programIoButton, &QToolButton::clicked, this,
          &DebugPanel::showProgramIoRequested);
  metaLayout->addWidget(m_programIoButton);
  metaLayout->addWidget(m_processSelector);
  metaLayout->addWidget(m_threadSelector);
  metaLayout->addWidget(m_debugStatusLabel);

  applyTransportIcons();

  toolbarLayout->addWidget(transportGroup);
  toolbarLayout->addWidget(createToolbarDivider());
  toolbarLayout->addWidget(stepGroup);
  toolbarLayout->addWidget(createToolbarDivider());
  toolbarLayout->addWidget(sessionGroup);
  toolbarLayout->addStretch(1);
  toolbarLayout->addWidget(metaGroup);
}

// When the toolbar no longer fits, the transport buttons drop their text labels
// (tooltips and shortcuts remain) instead of being clipped by the scroll area.
void DebugPanel::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  updateToolbarDensity();
}

void DebugPanel::updateToolbarDensity() {
  if (!m_toolbar) {
    return;
  }
  const auto buttons = m_toolbar->findChildren<QToolButton *>(
      QStringLiteral("debugToolbarButton"));
  if (buttons.isEmpty()) {
    return;
  }

  // Measure the toolbar with text labels; once compact, keep the last
  // measurement so widening restores the labels without flapping.
  if (!m_toolbarCompact) {
    m_toolbarTextWidth = m_toolbar->sizeHint().width();
  }

  constexpr int kPanelChrome = 48;
  const bool compact = width() < m_toolbarTextWidth + kPanelChrome;
  if (compact == m_toolbarCompact) {
    return;
  }
  m_toolbarCompact = compact;
  for (QToolButton *button : buttons) {
    button->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly
                                       : Qt::ToolButtonTextBesideIcon);
  }
  const auto dividers =
      m_toolbar->findChildren<QFrame *>(QStringLiteral("debugToolbarDivider"));
  for (QFrame *divider : dividers) {
    divider->setVisible(!compact);
  }
}

void DebugPanel::applyTransportIcons() {

  const QColor neutral = m_themeInitialized ? m_theme.foregroundColor
                                            : palette().color(QPalette::Text);
  const QColor accent = m_themeInitialized ? m_theme.accentColor : neutral;
  const QColor danger = m_themeInitialized ? m_theme.errorColor : neutral;

  const struct {
    QAction *action;
    DebugGlyphs::Glyph glyph;
    QColor color;
  } glyphs[] = {
      {m_continueAction, DebugGlyphs::Glyph::Play, accent},
      {m_pauseAction, DebugGlyphs::Glyph::Pause, neutral},
      {m_stepOverAction, DebugGlyphs::Glyph::StepOver, neutral},
      {m_stepIntoAction, DebugGlyphs::Glyph::StepInto, neutral},
      {m_stepOutAction, DebugGlyphs::Glyph::StepOut, neutral},
      {m_restartAction, DebugGlyphs::Glyph::Restart, neutral},
      {m_stopAction, DebugGlyphs::Glyph::Stop, danger},
  };

  for (const auto &entry : glyphs) {
    if (entry.action) {
      entry.action->setIcon(DebugGlyphs::icon(
          entry.glyph, entry.color, qMax(18, fontMetrics().height() - 4)));
    }
  }
}

QToolButton *DebugPanel::createToolbarButton(QAction *action,
                                             const QString &role) {
  QToolButton *button = new QToolButton(m_toolbar);
  button->setObjectName("debugToolbarButton");
  button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  button->setDefaultAction(action);
  button->setCursor(Qt::PointingHandCursor);
  if (!role.isEmpty()) {
    button->setProperty("role", role);
  }
  return button;
}

QWidget *DebugPanel::createToolbarDivider() {
  QFrame *divider = new QFrame(m_toolbar);
  divider->setObjectName("debugToolbarDivider");
  divider->setFrameShape(QFrame::NoFrame);
  divider->setMinimumHeight(22);
  return divider;
}

void DebugPanel::setupCallStack() {
  m_callStackTree = new QTreeWidget(this);
  m_callStackTree->setObjectName("debugCallStackTree");
  m_callStackTree->setHeaderLabels({tr("Function"), tr("File"), tr("Line")});
  m_callStackTree->setRootIsDecorated(false);
  m_callStackTree->setSelectionMode(QAbstractItemView::SingleSelection);
  m_callStackTree->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_callStackTree->setAlternatingRowColors(false);
  m_callStackTree->setUniformRowHeights(true);
  m_callStackTree->setAllColumnsShowFocus(false);
  m_callStackTree->setFrameShape(QFrame::NoFrame);
  m_callStackTree->setMouseTracking(true);
  m_callStackTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_callStackTree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_callStackTree->setItemDelegate(new DebugTreeDelegate(m_callStackTree));

  m_callStackTree->header()->setStretchLastSection(false);
  m_callStackTree->header()->setHighlightSections(false);
  m_callStackTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_callStackTree->header()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);
  m_callStackTree->header()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);

  connect(m_callStackTree, &QTreeWidget::itemClicked, this,
          &DebugPanel::onCallStackItemClicked);
  connect(m_callStackTree, &QTreeWidget::currentItemChanged, this,
          [this](QTreeWidgetItem *current, QTreeWidgetItem *) {
            if (current) {
              onCallStackItemClicked(current, 0);
            }
          });
}

void DebugPanel::setupVariables() {
  m_variablesTree = new QTreeWidget(this);
  m_variablesTree->setObjectName("debugVariablesTree");
  m_variablesTree->setHeaderLabels({tr("Name"), tr("Value"), tr("Type")});
  m_variablesTree->setSelectionMode(QAbstractItemView::SingleSelection);
  m_variablesTree->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_variablesTree->setAlternatingRowColors(false);
  m_variablesTree->setUniformRowHeights(true);
  m_variablesTree->setAllColumnsShowFocus(false);
  m_variablesTree->setFrameShape(QFrame::NoFrame);
  m_variablesTree->setMouseTracking(true);
  m_variablesTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_variablesTree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_variablesTree->setIndentation(14);
  m_variablesTree->setItemDelegate(new DebugTreeDelegate(m_variablesTree));

  m_variablesTree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_variablesTree, &QTreeWidget::customContextMenuRequested, this,
          &DebugPanel::showVariablesContextMenu);
  auto *setValue = new QAction(tr("Set Value…"), m_variablesTree);
  setValue->setShortcut(QKeySequence(Qt::Key_F2));
  setValue->setShortcutContext(Qt::WidgetShortcut);
  m_variablesTree->addAction(setValue);
  connect(setValue, &QAction::triggered, this,
          [this]() { editVariableValue(m_variablesTree->currentItem()); });

  m_variablesTree->header()->setStretchLastSection(false);
  m_variablesTree->header()->setHighlightSections(false);
  m_variablesTree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  connect(m_variablesTree->header(), &QHeaderView::sectionResized, this,
          [this](int section, int, int) {
            if (section == 0 && !m_variablesNameColumnAutofitting &&
                (QApplication::mouseButtons() & Qt::LeftButton)) {
              m_variablesNameColumnUserSized = true;
            }
          });
  m_variablesTree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  m_variablesTree->header()->setSectionResizeMode(
      2, QHeaderView::ResizeToContents);

  connect(m_variablesTree, &QTreeWidget::itemExpanded, this,
          &DebugPanel::onVariableItemExpanded);
  connect(m_variablesTree, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem *item, int) { inspectVariableItem(item); });
}

void DebugPanel::setupWatches() {

  QWidget *watchContainer = new QWidget(this);
  watchContainer->setObjectName("debugWatchContainer");
  QVBoxLayout *watchLayout = new QVBoxLayout(watchContainer);
  watchLayout->setContentsMargins(0, 0, 0, 0);
  watchLayout->setSpacing(6);

  m_watchTree = new QTreeWidget(watchContainer);
  m_watchTree->setObjectName("debugWatchTree");
  m_watchTree->setHeaderLabels({tr("Expression"), tr("Value"), tr("Type")});
  m_watchTree->setSelectionMode(QAbstractItemView::SingleSelection);
  m_watchTree->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_watchTree->setAlternatingRowColors(false);
  m_watchTree->setRootIsDecorated(true);
  m_watchTree->setUniformRowHeights(true);
  m_watchTree->setAllColumnsShowFocus(false);
  m_watchTree->setFrameShape(QFrame::NoFrame);
  m_watchTree->setMouseTracking(true);
  m_watchTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_watchTree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_watchTree->setIndentation(14);
  m_watchTree->setItemDelegate(new DebugTreeDelegate(m_watchTree));

  m_watchTree->header()->setStretchLastSection(false);
  m_watchTree->header()->setHighlightSections(false);
  m_watchTree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  m_watchTree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  m_watchTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

  connect(m_watchTree, &QTreeWidget::itemExpanded, this,
          &DebugPanel::onWatchItemExpanded);
  connect(
      m_watchTree, &QTreeWidget::itemDoubleClicked, this,
      [this](QTreeWidgetItem *item, int) { inspectVariableItem(item, true); });

  m_watchTree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_watchTree, &QTreeWidget::customContextMenuRequested, this,
          [this](const QPoint &pos) {
            QTreeWidgetItem *item = m_watchTree->itemAt(pos);
            if (!item)
              return;

            const QPersistentModelIndex index =
                m_watchTree->indexFromItem(item);
            QMenu menu;
            QAction *inspectAction = menu.addAction(tr("Inspect Value…"));
            if (supportsNativeBuffers()) {
              const auto expression =
                  item->parent() ? item->data(0, Qt::UserRole + 5).toString()
                                 : item->text(0);
              m_graphicsPanel->addInputMenu(menu, expression, index);
            }
            QAction *copyAction = menu.addAction(tr("Copy Value"));
            QAction *removeAction =
                item->parent() ? nullptr : menu.addAction(tr("Remove Watch"));
            QAction *chosen =
                menu.exec(m_watchTree->viewport()->mapToGlobal(pos));
            if (!index.isValid())
              return;
            if (chosen == inspectAction) {
              inspectVariableItem(item, true);
            } else if (chosen == copyAction) {
              QGuiApplication::clipboard()->setText(
                  item->data(0, Qt::UserRole + 4).isValid()
                      ? item->data(0, Qt::UserRole + 4).toString()
                      : item->text(1));
            } else if (removeAction && chosen == removeAction) {
              int watchId = item->data(0, Qt::UserRole).toInt();
              WatchManager::instance().removeWatch(watchId);
            }
          });

  watchLayout->addWidget(m_watchTree);

  QHBoxLayout *inputLayout = new QHBoxLayout();
  inputLayout->setContentsMargins(0, 0, 0, 0);

  m_watchInput = new QLineEdit(watchContainer);
  m_watchInput->setObjectName("debugWatchInput");
  m_watchInput->setPlaceholderText(tr("Add watch expression..."));
  m_watchInput->setClearButtonEnabled(true);
  m_watchInput->setMinimumHeight(34);
  connect(m_watchInput, &QLineEdit::returnPressed, this,
          &DebugPanel::onAddWatch);

  inputLayout->addWidget(m_watchInput);
  watchLayout->addLayout(inputLayout);
}

void DebugPanel::setupBreakpoints() {
  m_breakpointsTree = new QTreeWidget(this);
  m_breakpointsTree->setObjectName("debugBreakpointsTree");
  m_breakpointsTree->setHeaderLabels({tr(""), tr("Breakpoint"), tr("Details")});
  m_breakpointsTree->setRootIsDecorated(false);
  m_breakpointsTree->setSelectionMode(QAbstractItemView::SingleSelection);
  m_breakpointsTree->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_breakpointsTree->setAlternatingRowColors(false);
  m_breakpointsTree->setUniformRowHeights(true);
  m_breakpointsTree->setAllColumnsShowFocus(false);
  m_breakpointsTree->setFrameShape(QFrame::NoFrame);
  m_breakpointsTree->setMouseTracking(true);
  m_breakpointsTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_breakpointsTree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_breakpointsTree->setItemDelegate(new DebugTreeDelegate(m_breakpointsTree));
  m_breakpointsTree->setContextMenuPolicy(Qt::CustomContextMenu);

  m_breakpointsTree->header()->setStretchLastSection(true);
  m_breakpointsTree->header()->setHighlightSections(false);
  m_breakpointsTree->header()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  m_breakpointsTree->header()->setSectionResizeMode(
      1, QHeaderView::ResizeToContents);

  connect(m_breakpointsTree, &QTreeWidget::itemDoubleClicked, this,
          &DebugPanel::onBreakpointItemDoubleClicked);
  connect(m_breakpointsTree, &QTreeWidget::itemChanged, this,
          &DebugPanel::onBreakpointItemChanged);
  connect(m_breakpointsTree, &QTreeWidget::customContextMenuRequested, this,
          &DebugPanel::onBreakpointsContextMenuRequested);
}

void DebugPanel::setupConsole() {
  m_consoleOutput = new QPlainTextEdit(this);
  m_consoleOutput->setObjectName("debugConsoleOutput");
  m_consoleOutput->setReadOnly(true);
  m_consoleOutput->setUndoRedoEnabled(false);
  m_consoleOutput->document()->setMaximumBlockCount(MAX_DEBUG_CONSOLE_BLOCKS);
  QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  fixedFont.setPointSize(qMax(10, font().pointSize()));
  m_consoleOutput->setFont(fixedFont);
  m_consoleOutput->setFrameShape(QFrame::NoFrame);
  m_consoleOutput->setWordWrapMode(QTextOption::NoWrap);
  m_consoleOutput->setPlaceholderText(tr("Debug console output..."));
  m_consoleOutput->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(m_consoleOutput, &QPlainTextEdit::customContextMenuRequested, this,
          &DebugPanel::showConsoleContextMenu);

  m_consoleOutput->viewport()->installEventFilter(this);
  m_consoleOutput->installEventFilter(this);

  m_consoleInput = new QLineEdit(this);
  m_consoleInput->setObjectName("debugConsoleInput");
  m_consoleInput->setFont(fixedFont);
  m_consoleInput->setClearButtonEnabled(true);
  m_consoleInput->setMinimumHeight(UiMetrics::ControlHeight + 4);

  m_consoleInput->installEventFilter(this);

  connect(m_consoleInput, &QLineEdit::returnPressed, this,
          &DebugPanel::onConsoleInput);

  auto *splitter = new QSplitter(Qt::Horizontal, this);
  splitter->setObjectName("debugConsoleSplitter");
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(8);
  splitter->setToolTip(
      tr("Drag the divider to resize the console and value inspector"));
  auto *outputPane = new QWidget(splitter);
  outputPane->setObjectName("debugConsoleOutputPane");
  auto *outputLayout = new QVBoxLayout(outputPane);
  outputLayout->setContentsMargins(0, 0, 0, 0);
  outputLayout->setSpacing(6);
  splitter->addWidget(outputPane);
  m_consoleValueInspector = new DebugValueInspector(splitter);
  m_consoleValueInspector->setObjectName("debugConsoleValueInspector");
  splitter->addWidget(m_consoleValueInspector);
  splitter->setStretchFactor(0, 1);
  splitter->setStretchFactor(1, 3);
  splitter->setSizes({360, 840});
  m_consoleContent = splitter;
  connect(m_consoleValueInspector, &DebugValueInspector::addWatchRequested,
          this, [](const QString &expression) {
            WatchManager::instance().addWatch(expression);
          });
  connect(m_consoleValueInspector, &DebugValueInspector::inspectValueRequested,
          this, &DebugPanel::openValueInspector);

  setupConsoleToolbar();
  outputLayout->addWidget(m_consoleToolbar);
  outputLayout->addWidget(m_consoleOutput, 1);
  outputLayout->addWidget(m_consoleInput);
  updateConsoleInputAffordances();
}

void DebugPanel::setupConsoleToolbar() {
  m_consoleToolbar = new QWidget(this);
  m_consoleToolbar->setObjectName("debugConsoleToolbar");

  QHBoxLayout *layout = new QHBoxLayout(m_consoleToolbar);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(UiMetrics::ToolbarGroupSpacing);

  m_consoleFindInput = new QLineEdit(m_consoleToolbar);
  m_consoleFindInput->setObjectName("debugConsoleFind");
  m_consoleFindInput->setPlaceholderText(tr("Find in console…"));
  m_consoleFindInput->setClearButtonEnabled(true);
  m_consoleFindInput->setFixedHeight(UiMetrics::ControlHeight);
  m_consoleFindInput->setMinimumWidth(80);
  m_consoleFindInput->setMaximumWidth(260);
  connect(m_consoleFindInput, &QLineEdit::returnPressed, this,
          [this]() { findInConsole(false); });
  layout->addWidget(m_consoleFindInput, 1);
  // Search on the left, view toggles together on the right.
  layout->addStretch(1);

  m_consoleFollowAction = new QAction(tr("Follow"), this);
  m_consoleFollowAction->setObjectName("debugConsoleFollowAction");
  m_consoleFollowAction->setCheckable(true);
  m_consoleFollowAction->setChecked(true);
  m_consoleFollowAction->setToolTip(
      tr("Follow new output; scroll up to read history"));
  connect(m_consoleFollowAction, &QAction::toggled, this, [this](bool follow) {
    if (follow)
      followConsoleOutput();
  });
  auto *scrollBar = m_consoleOutput->verticalScrollBar();
  connect(scrollBar, &QScrollBar::actionTriggered, this, [this, scrollBar]() {
    m_consoleFollowAction->setChecked(scrollBar->sliderPosition() >=
                                      scrollBar->maximum() - 4);
  });
  connect(
      scrollBar, &QScrollBar::sliderMoved, this, [this, scrollBar](int value) {
        m_consoleFollowAction->setChecked(value >= scrollBar->maximum() - 4);
      });

  m_consoleWrapAction = new QAction(tr("Wrap"), this);
  m_consoleWrapAction->setCheckable(true);
  m_consoleWrapAction->setToolTip(tr("Wrap long lines instead of scrolling "
                                     "horizontally"));
  connect(m_consoleWrapAction, &QAction::toggled, this, [this](bool wrap) {
    m_consoleOutput->setWordWrapMode(
        wrap ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
  });
  m_consoleWrapAction->setChecked(true);

  m_consoleInspectorAction = new QAction(tr("Value"), this);
  m_consoleInspectorAction->setObjectName("debugConsoleInspectorAction");
  m_consoleInspectorAction->setCheckable(true);
  m_consoleInspectorAction->setChecked(true);
  m_consoleInspectorAction->setToolTip(
      tr("Show the latest evaluated value as a tree, table or formatted text"));
  connect(m_consoleInspectorAction, &QAction::toggled, m_consoleValueInspector,
          &QWidget::setVisible);
  m_consoleInspectorAction->setChecked(false);

  m_consoleClearAction = new QAction(tr("Clear"), this);
  m_consoleClearAction->setToolTip(tr("Clear the console output"));
  connect(m_consoleClearAction, &QAction::triggered, this, [this]() {
    m_consoleOutput->clear();
    m_consoleValueInspector->clear();
  });

  m_consoleDetachAction = new QAction(tr("Detach"), this);
  m_consoleDetachAction->setToolTip(
      tr("Open the console in its own window, where long output is readable"));
  connect(m_consoleDetachAction, &QAction::triggered, this,
          &DebugPanel::toggleConsoleDetached);

  for (QAction *action : {m_consoleFollowAction, m_consoleInspectorAction}) {
    QToolButton *button = new QToolButton(m_consoleToolbar);
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFixedHeight(UiMetrics::ControlHeight);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    button->setObjectName("debugConsoleToolButton");
    layout->addWidget(button);
  }
  auto *more = new QToolButton(m_consoleToolbar);
  more->setObjectName("debugConsoleMore");
  more->setText(tr("More"));
  more->setToolTip(tr("Console wrapping, detach and clear"));
  more->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(more);
  menu->addAction(m_consoleWrapAction);
  menu->addAction(m_consoleDetachAction);
  menu->addAction(m_consoleClearAction);
  more->setMenu(menu);
  layout->addWidget(more);
}

void DebugPanel::toggleConsoleDetached() {
  if (m_consoleWindow) {
    reattachConsole();
    return;
  }
  if (!m_consolePage || !m_inspectorStack) {
    return;
  }

  m_consoleWindow = new QWidget(window(), Qt::Window);
  m_consoleWindow->setWindowTitle(tr("Debug Console"));
  m_consoleWindow->setStyleSheet(styleSheet());
  PanelTypography::apply(m_consoleWindow, PanelTypography::contentFont(this));
  m_consoleWindow->setAttribute(Qt::WA_DeleteOnClose, false);
  m_consoleWindow->resize(1100, 640);

  auto *layout = new QVBoxLayout(m_consoleWindow);
  layout->setContentsMargins(UiMetrics::PanelMargin, UiMetrics::PanelMargin,
                             UiMetrics::PanelMargin, UiMetrics::PanelMargin);
  layout->setSpacing(0);

  m_inspectorStack->removeWidget(m_consolePage);
  layout->addWidget(m_consolePage);
  PanelTypography::apply(m_consoleWindow, PanelTypography::contentFont(this));
  m_consolePage->show();

  m_consoleWindow->installEventFilter(this);
  m_consoleWindow->show();
  m_consoleWindow->raise();

  m_consoleDetachAction->setText(tr("Attach"));
  m_consoleDetachAction->setToolTip(tr("Put the console back in the panel"));

  setInspectorTabLabel(4, tr("Console ↗"));
  setCurrentInspectorTab(0);
}

void DebugPanel::reattachConsole() {
  if (!m_consoleWindow || !m_consolePage || !m_inspectorStack) {
    return;
  }

  m_consoleWindow->removeEventFilter(this);
  m_consolePage->setParent(nullptr);
  m_inspectorStack->insertWidget(4, m_consolePage);

  m_consoleWindow->deleteLater();
  m_consoleWindow = nullptr;

  m_consoleDetachAction->setText(tr("Detach"));
  m_consoleDetachAction->setToolTip(
      tr("Open the console in its own window, where long output is readable"));
  setInspectorTabLabel(4, tr("Console"));
  setCurrentInspectorTab(4);
}

void DebugPanel::recallConsoleHistory(int direction) {
  if (m_consoleHistory.isEmpty()) {
    return;
  }

  if (m_consoleHistoryIndex == m_consoleHistory.size()) {
    m_consoleHistoryDraft = m_consoleInput->text();
  }

  const int target =
      qBound(0, m_consoleHistoryIndex + direction, m_consoleHistory.size());
  if (target == m_consoleHistoryIndex) {
    return;
  }
  m_consoleHistoryIndex = target;

  m_consoleInput->setText(target == m_consoleHistory.size()
                              ? m_consoleHistoryDraft
                              : m_consoleHistory.at(target));
  m_consoleInput->setCursorPosition(m_consoleInput->text().size());
}

void DebugPanel::findInConsole(bool backwards) {
  const QString needle = m_consoleFindInput->text();
  if (needle.isEmpty()) {
    return;
  }

  QTextDocument::FindFlags flags;
  if (backwards) {
    flags |= QTextDocument::FindBackward;
  }
  if (m_consoleOutput->find(needle, flags)) {
    return;
  }

  QTextCursor cursor = m_consoleOutput->textCursor();
  cursor.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
  m_consoleOutput->setTextCursor(cursor);
  if (!m_consoleOutput->find(needle, flags)) {
    appendConsoleLine(tr("No match for \"%1\"").arg(needle),
                      consoleMutedColor());
  }
}

QString
DebugPanel::expressionForVariableItem(const QTreeWidgetItem *item) const {
  if (!item) {
    return QString();
  }

  const QString evaluateName = item->data(0, Qt::UserRole + 1).toString();
  if (!evaluateName.isEmpty()) {
    return evaluateName;
  }
  if (!item->parent())
    return {};
  if (!item->parent()->parent())
    return item->text(0);
  return nativeChildExpression(expressionForVariableItem(item->parent()),
                               item->parent()->text(2), item->text(0));
}

bool DebugPanel::supportsNativeBuffers() const {
  return m_dapClient &&
         DebugValueFormatter::supportsNativeBuffers(m_dapClient->adapterId(),
                                                    m_dapClient->adapterType());
}

QString DebugPanel::nativeChildExpression(const QString &parent,
                                          const QString &type,
                                          const QString &name) const {
  return supportsNativeBuffers()
             ? DebugValueFormatter::childExpression(parent, type, name)
             : QString();
}

QString DebugPanel::arrayLengthExpression(const DapVariable &value) const {
  if (!supportsNativeBuffers() ||
      DebugValueFormatter::pointerDepth(value.type) < 2)
    return {};
  const QString name = value.evaluateName.trimmed();
  static const QRegularExpression identifier("^[A-Za-z_][A-Za-z_0-9]*$");
  if (!identifier.match(name).hasMatch())
    return {};
  QStringList candidates = {name + "_count", name + "Count", name + "_length",
                            name + "Length", name + "_size", name + "Size"};
  candidates << (name == QLatin1String("argv") ? "argc" : "count");
  for (const QString &candidate : candidates) {
    QTreeWidgetItem *length = nullptr;
    bool ambiguous = false;
    for (int scope = 0; scope < m_variablesTree->topLevelItemCount(); ++scope) {
      const auto *parent = m_variablesTree->topLevelItem(scope);
      const QString scopeName = parent->text(0).toLower();
      if (!scopeName.contains("local") && !scopeName.contains("arg"))
        continue;
      for (int i = 0; i < parent->childCount(); ++i) {
        auto *item = parent->child(i);
        if (item->text(0) == candidate) {
          ambiguous = length != nullptr;
          length = item;
        }
      }
    }
    if (!length || ambiguous)
      continue;
    bool valid = false;
    const qlonglong count =
        length->data(0, Qt::UserRole + 4).toString().toLongLong(&valid);
    if (valid && count >= 0 && count <= 10000)
      return candidate;
  }
  return {};
}

void DebugPanel::projectNativePointerArrays() {
  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_currentFrameId < 0 ||
      (!m_dapClient->adapterId().contains("gdb", Qt::CaseInsensitive) &&
       m_dapClient->adapterType().compare("gdb", Qt::CaseInsensitive) != 0))
    return;
  auto project = [this](QTreeWidgetItem *item, bool watch) {
    if (item->data(0, Qt::UserRole + 10).toBool() ||
        item->data(0, Qt::UserRole + 12).toBool())
      return;
    DapVariable value;
    value.type = item->text(2);
    value.evaluateName =
        watch ? item->text(0) : expressionForVariableItem(item);
    const QString length = arrayLengthExpression(value);
    if (length.isEmpty())
      return;
    auto *tree = watch ? m_watchTree : m_variablesTree;
    const int reference = item->data(0, Qt::UserRole + (watch ? 1 : 0)).toInt();
    item->setData(0, Qt::UserRole + 12, true);
    const int seq = m_dapClient->evaluate(
        QStringLiteral("(*(%1))@(%2)").arg(value.evaluateName, length),
        m_currentFrameId, "watch");
    m_nativeArrayRequests.insert(seq, {tree->indexFromItem(item), watch,
                                       m_currentFrameId, reference, length});
  };
  for (int s = 0; s < m_variablesTree->topLevelItemCount(); ++s) {
    auto *scope = m_variablesTree->topLevelItem(s);
    for (int i = 0; i < scope->childCount(); ++i)
      project(scope->child(i), false);
  }
  for (int i = 0; i < m_watchTree->topLevelItemCount(); ++i)
    project(m_watchTree->topLevelItem(i), true);
}

void DebugPanel::showVariablesContextMenu(const QPoint &pos) {
  QTreeWidgetItem *item = m_variablesTree->itemAt(pos);
  if (!item) {
    return;
  }

  const QString name = item->text(0);
  const QString value = item->data(0, Qt::UserRole + 4).isValid()
                            ? item->data(0, Qt::UserRole + 4).toString()
                            : item->text(1);
  const QString expression = expressionForVariableItem(item);
  const QString memoryReference = item->data(0, Qt::UserRole + 2).toString();

  QMenu menu(m_variablesTree);
  menu.setStyleSheet(UIStyleHelper::contextMenuStyle(m_theme));

  QAction *inspect = menu.addAction(tr("Inspect Value…"));
  QAction *inspectArray = nullptr;
  if (supportsNativeBuffers() && !expression.isEmpty() &&
      DebugValueFormatter::canViewBuffer(item->text(2), memoryReference))
    inspectArray = menu.addAction(tr("View as Array / Buffer…"));
  const QPersistentModelIndex index = m_variablesTree->indexFromItem(item);
  if (supportsNativeBuffers())
    m_graphicsPanel->addInputMenu(menu, expression, index);
  QAction *setValue = menu.addAction(tr("Set Value…"));
  setValue->setShortcut(QKeySequence(Qt::Key_F2));
  setValue->setEnabled(canSetVariable(item));
  menu.addSeparator();

  QAction *copyName = menu.addAction(tr("Copy Name"));
  QAction *copyValue = menu.addAction(tr("Copy Value"));
  copyValue->setEnabled(!value.isEmpty());
  QAction *copyExpression = menu.addAction(tr("Copy Expression"));
  copyExpression->setEnabled(!expression.isEmpty());

  menu.addSeparator();
  QAction *addWatch = menu.addAction(tr("Add to Watch"));
  addWatch->setEnabled(!expression.isEmpty());

  menu.addSeparator();
  QAction *expand = menu.addAction(tr("Expand"));
  QAction *collapse = menu.addAction(tr("Collapse"));
  const bool expandable =
      item->childCount() > 0 || item->data(0, Qt::UserRole).toInt() > 0;
  expand->setEnabled(expandable && !item->isExpanded());
  collapse->setEnabled(expandable && item->isExpanded());
  QAction *refresh = menu.addAction(tr("Refresh"));

  const bool canWatchData = m_dapClient &&
                            m_dapClient->supportsDataBreakpoints() &&
                            item->parent() != nullptr;
  const bool canViewMemory = m_dapClient && !memoryReference.isEmpty() &&
                             (m_dapClient->supportsReadMemoryRequest() ||
                              m_dapClient->supportsDisassembleRequest());
  QAction *breakOnChange = nullptr;
  QAction *viewMemory = nullptr;
  if (canWatchData || canViewMemory) {
    menu.addSeparator();
  }
  if (canWatchData) {
    breakOnChange = menu.addAction(tr("Break on Value Change..."));
  }
  if (canViewMemory) {
    viewMemory = menu.addAction(tr("View Memory / Disassembly"));
  }

  QAction *chosen = menu.exec(m_variablesTree->viewport()->mapToGlobal(pos));
  if (!chosen || !index.isValid()) {
    return;
  }

  if (chosen == inspect) {
    inspectVariableItem(item);
  } else if (chosen == setValue) {
    editVariableValue(item);
  } else if (inspectArray && chosen == inspectArray) {
    inspectVariableItem(item, false, true);
  } else if (chosen == copyName) {
    QGuiApplication::clipboard()->setText(name);
  } else if (chosen == copyValue) {
    QGuiApplication::clipboard()->setText(value);
  } else if (chosen == copyExpression) {
    QGuiApplication::clipboard()->setText(expression);
  } else if (chosen == addWatch) {
    WatchManager::instance().addWatch(expression);
  } else if (chosen == expand) {
    item->setExpanded(true);
  } else if (chosen == collapse) {
    item->setExpanded(false);
  } else if (chosen == refresh) {

    setCurrentFrame(m_currentFrameId);
  } else if (breakOnChange && chosen == breakOnChange) {
    requestDataBreakpointForVariable(item);
  } else if (viewMemory && chosen == viewMemory) {
    showMemoryViewer(memoryReference, name);
  }
}

bool DebugPanel::canSetVariable(const QTreeWidgetItem *item) const {
  // Scope rows have no parent; the rest need the reference they came from.
  return item && item->parent() && m_dapClient &&
         m_dapClient->state() == DapClient::State::Stopped &&
         m_dapClient->capabilities().value("supportsSetVariable").toBool() &&
         item->data(0, Qt::UserRole + 3).toInt() > 0;
}

void DebugPanel::editVariableValue(const QTreeWidgetItem *item) {
  if (!canSetVariable(item)) {
    return;
  }
  const QString name = item->text(0);
  const int reference = item->data(0, Qt::UserRole + 3).toInt();
  const int frameId = m_currentFrameId;
  const DapClient *client = m_dapClient;
  // Short one-line values are worth editing; long previews are retyped.
  QString current = item->data(0, Qt::UserRole + 4).toString();
  if (current.size() > 200 || current.contains(QLatin1Char('\n'))) {
    current.clear();
  }

  QInputDialog dialog(this);
  dialog.setWindowTitle(tr("Set Value"));
  dialog.setLabelText(tr("New value for %1:").arg(name));
  dialog.setTextValue(current);
  dialog.setMinimumWidth(420);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  const QString value = dialog.textValue().trimmed();
  // The program or the selected process can change while the dialog is open.
  if (value.isEmpty() || !m_dapClient || client != m_dapClient ||
      frameId != m_currentFrameId ||
      m_dapClient->state() != DapClient::State::Stopped) {
    return;
  }
  m_dapClient->setVariable(reference, name, value);
}

void DebugPanel::refreshAfterChange() {
  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_stepInProgress || m_currentFrameId < 0) {
    return;
  }
  m_dapClient->getScopes(m_currentFrameId);
  WatchManager::instance().evaluateAll(m_currentFrameId);
  m_graphicsPanel->dataChanged();
}

void DebugPanel::inspectVariableItem(QTreeWidgetItem *item, bool watch,
                                     bool array) {
  if (!item)
    return;
  DapVariable value;
  value.name = item->text(0);
  value.value = item->data(0, Qt::UserRole + 4).isValid()
                    ? item->data(0, Qt::UserRole + 4).toString()
                    : item->text(1);
  value.type = item->text(2);
  value.variablesReference =
      item->data(0, Qt::UserRole + (watch ? 1 : 0)).toInt();
  value.evaluateName =
      watch ? (item->parent() ? item->data(0, Qt::UserRole + 5).toString()
                              : item->text(0))
            : expressionForVariableItem(item);
  if (!watch) {
    value.indexedVariables = item->data(0, Qt::UserRole + 5).toInt();
    value.namedVariables = item->data(0, Qt::UserRole + 6).toInt();
    value.memoryReference = item->data(0, Qt::UserRole + 2).toString();
  } else {
    value.indexedVariables = item->data(0, Qt::UserRole + 7).toInt();
    value.namedVariables = item->data(0, Qt::UserRole + 8).toInt();
    value.memoryReference = item->data(0, Qt::UserRole + 9).toString();
  }
  value.hasIndexedVariables = item->data(0, Qt::UserRole + 10).toBool();
  value.hasNamedVariables = item->data(0, Qt::UserRole + 11).toBool();
  openValueInspector(value, m_currentFrameId, 0, array);
}

void DebugPanel::openValueInspector(const DapVariable &value, int frameId,
                                    int threadId, bool array) {
  auto *dialog = new StyledDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Inspect — %1").arg(value.name));
  dialog->resize(900, 620);
  auto *layout = new QVBoxLayout(dialog);
  auto *inspector = new DebugValueInspector(dialog);
  PanelTypography::apply(inspector, PanelTypography::contentFont(this));
  layout->addWidget(inspector);
  inspector->setDapClient(m_dapClient);
  const QString length =
      frameId == m_currentFrameId ? arrayLengthExpression(value) : QString();
  inspector->setValue(value, frameId, length, threadId);
  connect(inspector, &DebugValueInspector::inspectValueRequested, this,
          &DebugPanel::openValueInspector);
  connect(inspector, &DebugValueInspector::addWatchRequested, this,
          [](const QString &expression) {
            WatchManager::instance().addWatch(expression);
          });
  if (m_themeInitialized) {
    dialog->applyTheme(m_theme);
    inspector->applyTheme(m_theme);
  }
  PanelTypography::apply(dialog, PanelTypography::contentFont(this));
  dialog->show();
  if (array)
    inspector->focusArrayControls();
}

QString DebugPanel::variableItemPath(const QTreeWidgetItem *item) {
  QStringList parts;
  for (; item; item = item->parent())
    parts.prepend(item->text(0));
  return parts.join(QChar(0x1f));
}

void DebugPanel::rememberVariableExpansion() {
  if (m_variablesTree->topLevelItemCount() == 0)
    return;
  m_expandedVariablePaths.clear();
  QTreeWidgetItemIterator it(m_variablesTree);
  while (*it) {
    if ((*it)->isExpanded())
      m_expandedVariablePaths.insert(variableItemPath(*it));
    ++it;
  }
}

void DebugPanel::requestDataBreakpointForVariable(QTreeWidgetItem *item) {
  if (!m_dapClient || !item) {
    return;
  }
  m_dataBreakpointRequestName = item->text(0);
  m_dataBreakpointRequestSeq = m_dapClient->dataBreakpointInfo(
      item->data(0, Qt::UserRole + 3).toInt(), item->text(0),
      m_currentFrameId > 0 ? m_currentFrameId : -1);
}

void DebugPanel::requestConsoleCompletions() {
  if (!m_dapClient || !m_consoleInput ||
      m_dapClient->state() != DapClient::State::Stopped ||
      !m_dapClient->supportsCompletionsRequest()) {
    return;
  }
  const QString text = m_consoleInput->text();
  const int column = m_consoleInput->cursorPosition() + 1;
  if (!m_completionItems.isEmpty() && text == m_completionText) {
    m_completionCycleIndex =
        (m_completionCycleIndex + 1) % m_completionItems.size();
    applyConsoleCompletion(m_completionItems.at(m_completionCycleIndex));
    return;
  }
  m_completionText = text;
  m_completionColumn = column;
  m_completionItems.clear();
  m_completionCycleIndex = -1;
  m_completionRequestSeq = m_dapClient->completions(
      text, column, m_currentFrameId > 0 ? m_currentFrameId : -1);
}

void DebugPanel::applyConsoleCompletion(const DapCompletionItem &item) {
  const QString base = m_completionText;
  const int cursorIndex = qBound(0, m_completionColumn - 1, base.size());
  int start = item.start >= 0 ? item.start : cursorIndex;
  int length = item.length > 0 ? item.length : cursorIndex - start;
  if (item.start < 0) {
    int wordStart = cursorIndex;
    while (wordStart > 0 && (base.at(wordStart - 1).isLetterOrNumber() ||
                             base.at(wordStart - 1) == QLatin1Char('_'))) {
      --wordStart;
    }
    start = wordStart;
    length = cursorIndex - wordStart;
  }
  start = qBound(0, start, base.size());
  length = qBound(0, length, base.size() - start);
  QString result = base;
  result.replace(start, length, item.insertText());
  m_consoleInput->setText(result);
  m_consoleInput->setCursorPosition(start + item.insertText().size());
  m_completionText = result;
  m_completionColumn = m_consoleInput->cursorPosition() + 1;
}

void DebugPanel::showMemoryViewer(const QString &memoryReference,
                                  const QString &title) {
  if (!m_dapClient) {
    return;
  }
  auto *dialog = new QDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Memory: %1 (%2)").arg(title, memoryReference));
  dialog->resize(720, 420);
  auto *layout = new QVBoxLayout(dialog);
  auto *tabs = new QTabWidget(dialog);
  layout->addWidget(tabs);

  QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  auto *hexView = new QPlainTextEdit(dialog);
  hexView->setReadOnly(true);
  hexView->setFont(mono);
  hexView->setLineWrapMode(QPlainTextEdit::NoWrap);
  hexView->setPlainText(tr("Loading..."));
  tabs->addTab(hexView, tr("Hex"));

  auto *disView = new QPlainTextEdit(dialog);
  disView->setReadOnly(true);
  disView->setFont(mono);
  disView->setLineWrapMode(QPlainTextEdit::NoWrap);
  disView->setPlainText(tr("Loading..."));
  tabs->addTab(disView, tr("Disassembly"));

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  layout->addWidget(buttons);

  QPointer<DapClient> client = m_dapClient;
  auto memSeq = QSharedPointer<int>::create(-1);
  auto disSeq = QSharedPointer<int>::create(-1);

  connect(client, &DapClient::memoryReceived, hexView,
          [hexView, memSeq](int seq, const DapMemoryChunk &chunk) {
            if (seq != *memSeq) {
              return;
            }
            QStringList lines;
            bool ok = false;
            const qulonglong base = chunk.address.toULongLong(&ok, 0);
            for (int i = 0; i < chunk.data.size(); i += 16) {
              const QByteArray row = chunk.data.mid(i, 16);
              QString hex;
              QString ascii;
              for (int j = 0; j < 16; ++j) {
                if (j < row.size()) {
                  const uchar c = static_cast<uchar>(row.at(j));
                  hex += QStringLiteral("%1 ").arg(c, 2, 16, QLatin1Char('0'));
                  ascii += (c >= 32 && c < 127) ? QChar(c) : QChar('.');
                } else {
                  hex += QStringLiteral("   ");
                }
              }
              const QString addr =
                  ok ? QStringLiteral("0x%1").arg(base + i, 8, 16,
                                                  QLatin1Char('0'))
                     : QStringLiteral("+%1").arg(i, 4, 16, QLatin1Char('0'));
              lines << QStringLiteral("%1  %2 %3").arg(addr, hex, ascii);
            }
            if (chunk.unreadableBytes > 0) {
              lines << QObject::tr("(%1 bytes unreadable)")
                           .arg(chunk.unreadableBytes);
            }
            hexView->setPlainText(lines.join(QLatin1Char('\n')));
          });
  connect(client, &DapClient::memoryFailed, hexView,
          [hexView, memSeq](int seq, const QString &message) {
            if (seq == *memSeq) {
              hexView->setPlainText(message);
            }
          });
  connect(client, &DapClient::disassemblyReceived, disView,
          [disView, disSeq](int seq,
                            const QList<DapDisassembledInstruction> &items) {
            if (seq != *disSeq) {
              return;
            }
            QStringList lines;
            for (const DapDisassembledInstruction &ins : items) {
              QString line = QStringLiteral("%1  %2  %3")
                                 .arg(ins.address, -14)
                                 .arg(ins.instructionBytes, -24)
                                 .arg(ins.instruction);
              if (!ins.symbol.isEmpty()) {
                line += QStringLiteral("   ; <%1>").arg(ins.symbol);
              }
              lines << line;
            }
            disView->setPlainText(lines.join(QLatin1Char('\n')));
          });
  connect(client, &DapClient::disassemblyFailed, disView,
          [disView, disSeq](int seq, const QString &message) {
            if (seq == *disSeq) {
              disView->setPlainText(message);
            }
          });

  *memSeq = client->readMemory(memoryReference, 256);
  *disSeq = client->disassemble(memoryReference, 64, -8);
  PanelTypography::apply(dialog, PanelTypography::contentFont(this));
  dialog->show();
}

void DebugPanel::showConsoleContextMenu(const QPoint &pos) {
  QMenu menu(m_consoleOutput);
  menu.setStyleSheet(UIStyleHelper::contextMenuStyle(m_theme));

  QAction *copy = menu.addAction(tr("Copy"));
  copy->setEnabled(m_consoleOutput->textCursor().hasSelection());
  QAction *copyAll = menu.addAction(tr("Copy All"));
  QAction *selectAll = menu.addAction(tr("Select All"));
  menu.addSeparator();
  QAction *wrap = menu.addAction(tr("Word Wrap"));
  wrap->setCheckable(true);
  wrap->setChecked(m_consoleOutput->wordWrapMode() != QTextOption::NoWrap);
  menu.addSeparator();
  QAction *clear = menu.addAction(tr("Clear"));

  QAction *chosen = menu.exec(m_consoleOutput->viewport()->mapToGlobal(pos));
  if (chosen == copy) {
    m_consoleOutput->copy();
  } else if (chosen == copyAll) {
    QGuiApplication::clipboard()->setText(m_consoleOutput->toPlainText());
  } else if (chosen == selectAll) {
    m_consoleOutput->selectAll();
  } else if (chosen == wrap) {
    m_consoleWrapAction->setChecked(wrap->isChecked());
  } else if (chosen == clear) {
    m_consoleOutput->clear();
  }
}

void DebugPanel::navigateToConsoleLocation(const QString &lineText) {

  static const QRegularExpression pathLine(
      QStringLiteral("([^\\s\"'<>|]+\\.[A-Za-z0-9_+]+):(\\d+)"));
  static const QRegularExpression pythonFrame(
      QStringLiteral("File \"([^\"]+)\", line (\\d+)"));

  QString path;
  int line = 0;

  QRegularExpressionMatch match = pythonFrame.match(lineText);
  if (match.hasMatch()) {
    path = match.captured(1);
    line = match.captured(2).toInt();
  } else {
    match = pathLine.match(lineText);
    if (match.hasMatch()) {
      path = match.captured(1);
      line = match.captured(2).toInt();
    }
  }

  if (path.isEmpty() || line <= 0) {
    return;
  }
  emit locationClicked(path, line, 0);
}

void DebugPanel::updateConsoleInputAffordances() {
  if (!m_consoleInput) {
    return;
  }

  const DapClient::State state =
      m_dapClient ? m_dapClient->state() : DapClient::State::Disconnected;

  if (state == DapClient::State::Stopped) {
    QString frameLabel;
    for (const DapStackFrame &frame : m_stackFrames) {
      if (frame.id == m_currentFrameId) {
        frameLabel = frame.name;
        break;
      }
    }
    m_consoleInput->setPlaceholderText(
        frameLabel.isEmpty() ? tr("Evaluate expression…")
                             : tr("Evaluate in %1…").arg(frameLabel));
  } else if (state == DapClient::State::Running) {
    m_consoleInput->setPlaceholderText(
        m_programIoButton->isEnabled()
            ? tr("For program input, open Program I/O. Pause to evaluate "
                 "expressions.")
            : tr("Pause execution to evaluate expressions"));
  } else {
    m_consoleInput->setPlaceholderText(
        tr("Start debugging to evaluate expressions"));
  }
}

QJsonArray DebugPanel::currentExceptionBreakpointFilters() const {
  QString adapterId = m_dapClient ? m_dapClient->adapterId() : QString();
  if (!adapterId.isEmpty()) {
    const auto adapter = DebugAdapterRegistry::instance().adapter(adapterId);
    if (adapter) {
      return adapter->config().exceptionBreakpointFilters;
    }
  }

  QJsonArray merged;
  QSet<QString> seen;
  const auto adapters = DebugAdapterRegistry::instance().allAdapters();
  for (const auto &adapter : adapters) {
    if (!adapter) {
      continue;
    }
    const QJsonArray filters = adapter->config().exceptionBreakpointFilters;
    for (const QJsonValue &filterValue : filters) {
      const QJsonObject filter = filterValue.toObject();
      const QString filterId = filter["filter"].toString();
      if (filterId.isEmpty() || seen.contains(filterId)) {
        continue;
      }
      seen.insert(filterId);
      merged.append(filter);
    }
  }
  return merged;
}

void DebugPanel::rebuildExceptionBreakpointMenu() {
  if (!m_exceptionBreakpointsMenu) {
    return;
  }

  m_exceptionBreakpointsMenu->clear();
  const QJsonArray filters = currentExceptionBreakpointFilters();
  const QStringList enabledFilters =
      BreakpointManager::instance().enabledExceptionFilters();

  if (filters.isEmpty()) {
    QAction *emptyAction =
        m_exceptionBreakpointsMenu->addAction(tr("No exception filters"));
    emptyAction->setEnabled(false);
    return;
  }

  for (const QJsonValue &filterValue : filters) {
    const QJsonObject filter = filterValue.toObject();
    const QString filterId = filter["filter"].toString();
    if (filterId.isEmpty()) {
      continue;
    }
    const QString label = filter["label"].toString(filterId);
    QAction *action = m_exceptionBreakpointsMenu->addAction(label);
    action->setCheckable(true);
    action->setChecked(enabledFilters.contains(filterId));
    connect(action, &QAction::toggled, this, [filterId](bool checked) {
      QStringList filters =
          BreakpointManager::instance().enabledExceptionFilters();
      if (checked) {
        if (!filters.contains(filterId)) {
          filters.append(filterId);
        }
      } else {
        filters.removeAll(filterId);
      }
      BreakpointManager::instance().setExceptionBreakpoints(filters);
    });
  }
}

void DebugPanel::updateSectionSummaries() {
  if (m_inspectorStack) {
    const int scopeCount =
        m_variablesTree ? m_variablesTree->topLevelItemCount() : 0;
    const int watchCount = m_watchTree ? m_watchTree->topLevelItemCount() : 0;
    const int sourceCount =
        BreakpointManager::instance().allBreakpoints().size();
    const int functionCount =
        BreakpointManager::instance().allFunctionBreakpoints().size();
    const int dataCount =
        BreakpointManager::instance().allDataBreakpoints().size();

    const QStringList enabledExceptionFilters =
        BreakpointManager::instance().enabledExceptionFilters();
    int exceptionCount = 0;
    for (const QJsonValue &filterValue : currentExceptionBreakpointFilters()) {
      if (enabledExceptionFilters.contains(
              filterValue.toObject()["filter"].toString())) {
        ++exceptionCount;
      }
    }

    // Keep the process thread count separate from the selected stack depth.
    setInspectorTabLabel(0, m_stackFrames.isEmpty()
                                ? tr("Stack")
                                : tr("Stack (%1)").arg(m_stackFrames.size()));
    if (auto *stack = m_inspectorTabButtons.value(0)) {
      const auto counts = m_threads.isEmpty() && m_stackFrames.isEmpty()
                              ? QString()
                              : tr("Process threads (%1)\nFrames shown (%2)")
                                    .arg(m_threads.size())
                                    .arg(m_stackFrames.size());
      stack->setToolTip(counts);
      stack->setAccessibleDescription(counts);
    }
    setInspectorTabLabel(1, scopeCount > 0
                                ? tr("Variables (%1)").arg(scopeCount)
                                : tr("Variables"));
    setInspectorTabLabel(2, watchCount > 0 ? tr("Watches (%1)").arg(watchCount)
                                           : tr("Watches"));

    const int breakpointTotal =
        sourceCount + functionCount + dataCount + exceptionCount;
    setInspectorTabLabel(3, breakpointTotal > 0
                                ? tr("Breakpoints (%1)").arg(breakpointTotal)
                                : tr("Breakpoints"));
    setInspectorTabLabel(4, m_consoleWindow ? tr("Console ↗") : tr("Console"));
  }

  if (m_exceptionBreakpointsButton) {
    m_exceptionBreakpointsButton->setEnabled(
        !currentExceptionBreakpointFilters().isEmpty());
  }
}

void DebugPanel::refreshProcessSelector() {
  if (!m_processSelector)
    return;
  const QSignalBlocker blocker(m_processSelector);
  m_processSelector->clear();
  for (DebugSession *session : DebugSessionManager::instance().allSessions()) {
    const QString state =
        session->state() == DebugSession::State::Stopped   ? tr("Paused")
        : session->state() == DebugSession::State::Running ? tr("Running")
                                                           : tr("Starting");
    const QString label =
        QString("%1%2%3 · %4")
            .arg(session->parentSessionId().isEmpty() ? QString()
                                                      : QStringLiteral("↳ "),
                 session->name(),
                 session->processId() > 0
                     ? QString(" [%1]").arg(session->processId())
                     : QString(),
                 state);
    m_processSelector->addItem(label, session->id());
    m_processSelector->setItemData(m_processSelector->count() - 1, label,
                                   Qt::ToolTipRole);
    if (session->client() == m_dapClient)
      m_processSelector->setCurrentIndex(m_processSelector->count() - 1);
  }
  m_processSelector->setEnabled(m_processSelector->count() > 0);
  m_processSelector->setVisible(m_processSelector->count() > 1);
}

void DebugPanel::setDapClient(DapClient *client) {
  if (m_dapClient == client)
    return;
  if (m_dapClient) {
    disconnect(m_dapClient, nullptr, this, nullptr);
  }

  m_dapClient = client;
  setProgramIoAvailable(false);
  m_consoleValueInspector->setDapClient(client);
  m_concurrencyPanel->setFrameContext(client, -1);
  m_graphicsPanel->setFrameContext(client, -1);
  if (m_dapClient) {
    clearAll();
    for (DebugSession *session :
         DebugSessionManager::instance().allSessions()) {
      if (session->client() == client) {
        m_consoleOutput->setPlainText(session->outputHistory());
        break;
      }
    }
  } else {

    clearSessionState();
  }

  if (m_dapClient) {
    connect(m_dapClient, &DapClient::stateChanged, this,
            [this](DapClient::State state) {
              if (state == DapClient::State::Running) {
                onContinued();
              } else if (state != DapClient::State::Stopped) {
                clearSessionState();
              }
              updateToolbarState();
            });
    connect(m_dapClient, &DapClient::error, this,
            [this](const QString &message) {
              appendConsoleLine(message, consoleErrorColor());
              recoverExecutionRequest();
            });
    connect(m_dapClient, &DapClient::stopped, this, &DebugPanel::onStopped);
    connect(m_dapClient, &DapClient::continued, this,
            [this](int thread, bool all) {
              if (all || !m_dapClient->isThreadStopped(m_currentThreadId)) {
                onContinued();
                if (m_dapClient->state() == DapClient::State::Stopped) {
                  m_currentThreadId = m_dapClient->currentThreadId();
                  m_dapClient->getThreads();
                }
              } else if (thread == m_lastStoppedThreadId) {
                m_expectStopEvent = true;
                m_hasLastStopEvent = false;
              }
            });
    connect(m_dapClient, &DapClient::threadEvent, this,
            [this](int thread, const QString &reason) {
              if (reason == QLatin1String("exited") &&
                  thread == m_currentThreadId) {
                onContinued();
                m_currentThreadId = m_dapClient->currentThreadId();
              }
              QTimer::singleShot(0, this, [this]() {
                if (m_dapClient &&
                    m_dapClient->state() == DapClient::State::Stopped)
                  m_dapClient->getThreads();
              });
            });
    connect(m_dapClient, &DapClient::terminated, this,
            &DebugPanel::onTerminated);
    connect(m_dapClient, &DapClient::restarting, this, [this]() {
      clearSessionState();
      updateToolbarState();
    });
    connect(m_dapClient, &DapClient::threadsReceived, this,
            &DebugPanel::onThreadsReceived);
    connect(m_dapClient, &DapClient::stackTraceReceived, this,
            &DebugPanel::onStackTraceReceived);
    connect(m_dapClient, &DapClient::scopesReceived, this,
            &DebugPanel::onScopesReceived);
    connect(m_dapClient, &DapClient::variablesReceived, this,
            &DebugPanel::onVariablesReceived);
    connect(m_dapClient, &DapClient::variableSet, this,
            [this](const QString &, const QString &, const QString &) {
              refreshAfterChange();
            });
    connect(m_dapClient, &DapClient::variablesFailed, this,
            [this](int reference, const QString &message) {
              m_pendingVariableRequests.remove(reference);
              m_pendingScopeVariableLoads.remove(reference);
              if (auto *item = m_variableRefToItem.value(reference)) {
                if (!item->parent() &&
                    item->text(0).contains("local", Qt::CaseInsensitive) &&
                    hasLocalsFallbackCommand()) {
                  requestLocalsFallback(reference);
                  return;
                }
                item->setText(1, tr("Unavailable"));
                item->setToolTip(1, message);
              }
              appendConsoleLine(
                  tr("Variables unavailable for the selected frame: %1")
                      .arg(message),
                  consoleMutedColor());
            });
    connect(m_dapClient, &DapClient::output, this,
            &DebugPanel::onOutputReceived);
    connect(m_dapClient, &DapClient::evaluateValueReceived, this,
            &DebugPanel::onEvaluateResult);
    connect(m_dapClient, &DapClient::evaluateResponseError, this,
            &DebugPanel::onEvaluateError);
    connect(m_dapClient, &DapClient::exceptionInfoReceived, this,
            &DebugPanel::onExceptionInfoReceived);
    connect(m_dapClient, &DapClient::completionsReceived, this,
            [this](int seq, const QList<DapCompletionItem> &items) {
              if (seq != m_completionRequestSeq || items.isEmpty()) {
                return;
              }
              if (m_consoleInput->text() != m_completionText) {
                return;
              }
              m_completionItems = items;
              if (items.size() == 1) {
                m_completionCycleIndex = 0;
                applyConsoleCompletion(items.first());
                m_completionItems.clear();
                return;
              }
              QStringList labels;
              for (const DapCompletionItem &item : items) {
                labels << item.label;
                if (labels.size() >= 30) {
                  break;
                }
              }
              appendConsoleLine(labels.join(QStringLiteral("  ")),
                                consoleMutedColor());
              m_completionCycleIndex = 0;
              applyConsoleCompletion(items.first());
            });
    connect(m_dapClient, &DapClient::dataBreakpointInfoReceived, this,
            [this](int seq, const DapDataBreakpointInfo &info) {
              if (seq != m_dataBreakpointRequestSeq) {
                return;
              }
              if (!info.isValid()) {
                appendConsoleLine(tr("Cannot break on '%1': %2")
                                      .arg(m_dataBreakpointRequestName,
                                           info.description.isEmpty()
                                               ? tr("not watchable")
                                               : info.description),
                                  consoleErrorColor());
                return;
              }
              QString accessType = QStringLiteral("write");
              if (info.accessTypes.size() > 1) {
                bool ok = false;
                accessType = QInputDialog::getItem(
                    this, tr("Data Breakpoint"), tr("Break when value is:"),
                    info.accessTypes,
                    info.accessTypes.indexOf("write") >= 0
                        ? info.accessTypes.indexOf("write")
                        : 0,
                    false, &ok);
                if (!ok) {
                  return;
                }
              } else if (info.accessTypes.size() == 1) {
                accessType = info.accessTypes.first();
              }
              BreakpointManager::instance().addDataBreakpoint(
                  info.dataId, accessType,
                  info.description.isEmpty() ? m_dataBreakpointRequestName
                                             : info.description);
            });
    connect(m_dapClient, &DapClient::dataBreakpointInfoFailed, this,
            [this](int seq, const QString &message) {
              if (seq == m_dataBreakpointRequestSeq) {
                appendConsoleLine(tr("Data breakpoint failed: %1").arg(message),
                                  consoleErrorColor());
              }
            });
    connect(m_dapClient, &DapClient::requestTimedOut, this,
            [this](const QString &command) {
              appendConsoleLine(
                  tr("Debug adapter did not answer '%1' in time.").arg(command),
                  consoleErrorColor());
              recoverExecutionRequest();
            });
    connect(m_dapClient, &DapClient::exited, this, [this](int exitCode) {
      appendConsoleLine(tr("Program exited with code %1.").arg(exitCode),
                        consoleMutedColor());
    });

    WatchManager::instance().setDapClient(m_dapClient);

    QTimer::singleShot(0, this, [this]() {
      if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped) {
        return;
      }

      m_expectStopEvent = false;
      m_currentThreadId = m_dapClient->currentThreadId();
      if (m_currentThreadId > 0) {
        m_dapClient->getStackTrace(m_currentThreadId, 0,
                                   MAX_STACK_FRAMES_PER_REFRESH);
      } else {
        m_dapClient->getThreads();
      }
    });

    if (m_dapClient->state() == DapClient::State::Running) {
      appendConsoleLine(
          tr("Program is running. Variables and watches appear after a "
             "breakpoint or pause. If the program is waiting for input, type "
             "in the terminal panel."),
          consoleMutedColor());
    }
  }

  updateToolbarState();
  updateSectionSummaries();
  refreshProcessSelector();
}

void DebugPanel::setProgramIoAvailable(bool available) {
  m_programIoButton->setEnabled(available);
  updateConsoleInputAffordances();
  m_callStackTree->viewport()->update();
  m_variablesTree->viewport()->update();
}

void DebugPanel::clearAll() {
  clearSessionState();
  m_consoleOutput->clear();
  m_consoleValueInspector->clear();
}

void DebugPanel::clearSessionState() {
  m_nativeArrayRequests.clear();
  m_consoleValueInspector->invalidate();
  emit executionLocationChanged(QString(), 0);
  clearInlineValues();
  m_callStackTree->clear();
  resetVariablesTree();
  m_variablesNameColumnUserSized = false;
  m_stepInProgress = false;
  m_expectStopEvent = true;
  m_hasLastStopEvent = false;
  m_lastStoppedThreadId = 0;
  m_lastStoppedReason = DapStoppedReason::Unknown;
  if (!m_dapClient || !m_dapClient->hasPendingInteractiveEvaluation())
    m_pendingConsoleEvaluations.clear();
  m_hoverRequestSeq = 0;
  m_previousVariableValues.clear();
  m_expandedVariablePaths.clear();
  resetWatchValues();
  m_threads.clear();
  m_stackFrames.clear();
  m_currentThreadId = 0;
  m_currentFrameId = -1;
  m_concurrencyPanel->setFrameContext(m_dapClient, -1);
  m_graphicsPanel->setFrameContext(m_dapClient, -1);
  m_threadSelector->clear();
  m_threadSelector->setEnabled(false);
  m_threadSelector->setVisible(false);
  updateSectionSummaries();
}

void DebugPanel::clearInlineValues() {
  if (m_inlineValues.isEmpty()) {
    return;
  }
  m_inlineValues.clear();
  emit inlineValuesChanged(QString(), 0, QString(), {});
}

void DebugPanel::publishInlineValues() {
  for (const DapStackFrame &frame : std::as_const(m_stackFrames)) {
    if (frame.id == m_currentFrameId && !frame.source.path.isEmpty() &&
        frame.line > 0) {
      emit inlineValuesChanged(frame.source.path, frame.line, frame.name,
                               m_inlineValues);
      return;
    }
  }
}

void DebugPanel::setCurrentFrame(int frameId) {
  if (frameId != m_currentFrameId) {
    clearInlineValues();
  }
  m_currentFrameId = frameId;
  m_concurrencyPanel->setFrameContext(m_dapClient, frameId);
  m_graphicsPanel->setFrameContext(m_dapClient, frameId);

  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    m_dapClient->getScopes(frameId);
  }
}

void DebugPanel::onStopped(const DapStoppedEvent &event) {
  const int eventThreadId =
      event.threadId > 0 ? event.threadId : m_currentThreadId;
  const bool duplicateStop = !m_expectStopEvent && m_hasLastStopEvent &&
                             eventThreadId == m_lastStoppedThreadId &&
                             event.reason == m_lastStoppedReason;
  if (duplicateStop) {
    LOG_DEBUG("DebugPanel: Ignoring duplicate stopped event");
    return;
  }

  clearInlineValues();
  m_expectStopEvent = false;
  m_hasLastStopEvent = true;
  m_lastStoppedThreadId = eventThreadId;
  m_lastStoppedReason = event.reason;
  m_stepInProgress = false;

  if (event.threadId > 0) {
    m_currentThreadId = event.threadId;
  }

  QString reasonText;
  switch (event.reason) {
  case DapStoppedReason::Breakpoint:
    reasonText = tr("Paused on breakpoint");
    break;
  case DapStoppedReason::Step:
    reasonText = tr("Step completed");
    break;
  case DapStoppedReason::Exception:
    if (!event.description.isEmpty()) {
      reasonText = tr("Exception: %1").arg(event.description);
    } else if (!event.text.isEmpty()) {
      reasonText = tr("Exception: %1").arg(event.text);
    } else if (!event.rawReason.isEmpty() &&
               event.rawReason.compare("exception", Qt::CaseInsensitive) != 0) {

      reasonText =
          tr("Program halted by signal (%1)").arg(event.rawReason.toUpper());
    } else {
      reasonText = tr("Exception");
    }
    break;
  case DapStoppedReason::Pause:
    reasonText = tr("Paused");
    break;
  case DapStoppedReason::Entry:
    reasonText = tr("Entry point");
    break;
  default:
    reasonText = event.description.isEmpty()
                     ? tr("Stopped")
                     : tr("Stopped: %1").arg(event.description);
  }

  // Steps are reported by the location pill alone; other stops are logged
  // with where they happened once the stack trace arrives.
  m_pendingStopMessage.clear();
  if (event.reason != DapStoppedReason::Step &&
      event.rawReason != QLatin1String("function call")) {
    m_pendingStopMessage = reasonText;
  }

  if (event.reason == DapStoppedReason::Exception && m_dapClient &&
      !m_dapClient->supportsExceptionInfoRequest()) {
    appendConsoleLine(
        tr("The debug adapter does not provide exception details; check the "
           "adapter output above for the signal or error report."),
        consoleMutedColor());
  }

  rememberVariableExpansion();
  resetVariablesTree();

  if (m_dapClient) {
    const bool canFastRefreshOnStep =
        event.reason == DapStoppedReason::Step && m_currentThreadId > 0;
    if (canFastRefreshOnStep) {
      m_dapClient->getStackTrace(m_currentThreadId, 0,
                                 MAX_STACK_FRAMES_PER_REFRESH);
    } else {
      m_dapClient->getThreads();
    }
  }

  updateSectionSummaries();
  updateToolbarState();
}

void DebugPanel::onContinued() {
  m_nativeArrayRequests.clear();
  m_concurrencyPanel->setFrameContext(m_dapClient, -1);
  m_graphicsPanel->setFrameContext(m_dapClient, -1);
  emit executionLocationChanged(QString(), 0);
  clearInlineValues();
  m_stepInProgress = false;
  m_expectStopEvent = true;
  m_hasLastStopEvent = false;
  m_hoverRequestSeq = 0;
  if (!m_dapClient || !m_dapClient->hasPendingInteractiveEvaluation())
    m_pendingConsoleEvaluations.clear();
  QToolTip::hideText();
  m_callStackTree->clear();
  m_stackFrames.clear();
  m_currentFrameId = -1;
  WatchManager::instance().invalidateValues();
  m_threadSelector->setEnabled(false);
  // Switching between paused threads also comes through here. Only discard
  // the paused labels once the whole process resumes.
  if (m_dapClient && m_dapClient->state() == DapClient::State::Running) {
    m_threads.clear();
    m_threadSelector->clear();
    m_threadSelector->hide();
  }
  rememberVariableExpansion();
  resetVariablesTree();
  updateSectionSummaries();
  updateToolbarState();
}

void DebugPanel::onTerminated() {
  clearSessionState();
  appendConsoleLine(tr("Debug session ended."), consoleMutedColor());
  updateToolbarState();
}

void DebugPanel::recoverExecutionRequest() {
  if (!m_stepInProgress) {
    return;
  }
  m_stepInProgress = false;
  m_expectStopEvent = true;
  updateToolbarState();
  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped &&
      m_currentThreadId > 0) {
    m_dapClient->getStackTrace(m_currentThreadId, 0,
                               MAX_STACK_FRAMES_PER_REFRESH);
  }
}

void DebugPanel::onContinue() {
  if (m_stepInProgress)
    return;
  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    m_expectStopEvent = true;
    m_stepInProgress = true;
    emit executionLocationChanged(QString(), 0);
    updateToolbarState();
    m_dapClient->continueExecution(activeThreadId(),
                                   m_concurrencyPanel->singleThreadExecution());
  } else {
    emit startDebugRequested();
  }
}

void DebugPanel::onPause() {
  if (m_dapClient && m_dapClient->state() == DapClient::State::Running) {
    m_expectStopEvent = true;
    m_dapClient->pause(activeThreadId());
  }
}

void DebugPanel::onStepOver() {
  if (m_stepInProgress)
    return;
  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    const int threadId = activeThreadId();
    if (threadId > 0) {
      m_expectStopEvent = true;
      m_stepInProgress = true;
      emit executionLocationChanged(QString(), 0);
      updateToolbarState();
      m_dapClient->stepOver(threadId,
                            m_concurrencyPanel->singleThreadExecution());
    }
  }
}

void DebugPanel::onStepInto() {
  if (m_stepInProgress)
    return;
  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    const int threadId = activeThreadId();
    if (threadId > 0) {
      m_expectStopEvent = true;
      m_stepInProgress = true;
      emit executionLocationChanged(QString(), 0);
      updateToolbarState();
      m_dapClient->stepInto(threadId,
                            m_concurrencyPanel->singleThreadExecution());
    }
  }
}

void DebugPanel::onStepOut() {
  if (m_stepInProgress)
    return;
  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    const int threadId = activeThreadId();
    if (threadId > 0) {
      m_expectStopEvent = true;
      m_stepInProgress = true;
      emit executionLocationChanged(QString(), 0);
      updateToolbarState();
      m_dapClient->stepOut(threadId,
                           m_concurrencyPanel->singleThreadExecution());
    }
  }
}

void DebugPanel::onRestart() {
  emit executionLocationChanged(QString(), 0);
  emit restartDebugRequested();
}

void DebugPanel::onStop() {
  if (m_dapClient && m_dapClient->isDebugging()) {
    appendConsoleLine(tr("Stopping debug session..."), consoleMutedColor());
  }
  emit stopDebugRequested();
}

void DebugPanel::onThreadsReceived(const QList<DapThread> &threads) {
  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_stepInProgress) {
    return;
  }
  m_threads = threads;

  bool hasCurrentThread = false;

  m_threadSelector->blockSignals(true);
  m_threadSelector->clear();
  for (const DapThread &thread : threads) {
    m_threadSelector->addItem(
        QString("%1 · %2 · %3")
            .arg(thread.id)
            .arg(thread.name, m_dapClient->isThreadStopped(thread.id)
                                  ? tr("Paused")
                                  : tr("Running")),
        thread.id);
    if (thread.id == m_currentThreadId &&
        m_dapClient->isThreadStopped(thread.id)) {
      m_threadSelector->setCurrentIndex(m_threadSelector->count() - 1);
      hasCurrentThread = true;
    }
  }

  if (!threads.isEmpty() && !hasCurrentThread) {
    for (int i = 0; i < threads.size(); ++i) {
      if (m_dapClient->isThreadStopped(threads.at(i).id)) {
        m_currentThreadId = threads.at(i).id;
        m_dapClient->selectThread(m_currentThreadId);
        m_threadSelector->setCurrentIndex(i);
        hasCurrentThread = true;
        break;
      }
    }
  }

  m_threadSelector->setEnabled(!threads.isEmpty());
  m_threadSelector->setVisible(threads.size() > 1);
  if (QAbstractItemView *popup = m_threadSelector->view()) {
    int widest = m_threadSelector->width();
    const QFontMetrics metrics(popup->font());
    for (int i = 0; i < m_threadSelector->count(); ++i) {
      widest =
          qMax(widest,
               metrics.horizontalAdvance(m_threadSelector->itemText(i)) + 48);
    }
    popup->setMinimumWidth(widest);
  }
  m_threadSelector->blockSignals(false);

  if (m_dapClient && hasCurrentThread) {
    m_dapClient->getStackTrace(m_currentThreadId, 0,
                               MAX_STACK_FRAMES_PER_REFRESH);
  }
  updateSectionSummaries();
  updateToolbarState();
}

void DebugPanel::onStackTraceReceived(int threadId,
                                      const QList<DapStackFrame> &frames,
                                      int totalFrames) {
  Q_UNUSED(totalFrames);

  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_stepInProgress || threadId != m_currentThreadId) {
    return;
  }

  m_stackFrames = frames;
  m_callStackTree->clear();

  for (const DapStackFrame &frame : frames) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setText(0, frame.name);
    item->setText(1, frame.source.name);

    item->setText(2, frame.line > 0 ? QString::number(frame.line) : QString());
    item->setData(0, Qt::UserRole, frame.id);
    item->setData(0, Qt::UserRole + 1, frame.source.path);
    item->setData(0, Qt::UserRole + 2, frame.line);
    item->setData(0, Qt::UserRole + 3, frame.column);

    if (frame.presentationHint == "subtle") {
      item->setForeground(0, consoleMutedColor());
    }

    m_callStackTree->addTopLevelItem(item);
  }

  if (!frames.isEmpty()) {
    const DebugSettings &settings = DebugSettings::instance();
    const QString workspaceFolder = settings.workspaceFolder();
    const QFileInfo workspaceInfo(workspaceFolder);
    const QDir workspaceDir(workspaceInfo.canonicalFilePath().isEmpty()
                                ? workspaceFolder
                                : workspaceInfo.canonicalFilePath());
    const bool preferWorkspaceSource =
        !workspaceFolder.isEmpty() &&
        settings.generalSettings()
            .value("general")
            .toObject()
            .value(DebugSettings::KEY_JUST_MY_CODE)
            .toBool(true);

    int activeIndex = -1;
    int firstSourceIndex = -1;
    for (int i = 0; i < frames.size(); ++i) {
      const DapStackFrame &frame = frames.at(i);
      if (frame.source.path.isEmpty() || frame.line <= 0) {
        continue;
      }
      const QFileInfo sourceInfo(
          workspaceDir.absoluteFilePath(frame.source.path));
      if (!sourceInfo.isFile()) {
        continue;
      }
      if (firstSourceIndex < 0 && frame.presentationHint != "subtle") {
        firstSourceIndex = i;
      }

      const QString relativePath =
          workspaceDir.relativeFilePath(sourceInfo.canonicalFilePath());
      if (preferWorkspaceSource && QDir::isRelativePath(relativePath) &&
          relativePath != ".." && !relativePath.startsWith("../")) {
        activeIndex = i;
        break;
      }
    }
    if (activeIndex < 0) {
      activeIndex = firstSourceIndex >= 0 ? firstSourceIndex : 0;
    }

    const DapStackFrame &activeFrame = frames.at(activeIndex);
    if (!m_pendingStopMessage.isEmpty()) {
      const DapStackFrame &top = frames.first();
      QString where = top.name;
      if (!top.source.name.isEmpty() && top.line > 0) {
        where = tr("%1 · %2:%3").arg(top.name, top.source.name).arg(top.line);
      }
      appendConsoleLine(where.isEmpty()
                            ? m_pendingStopMessage
                            : tr("%1 in %2").arg(m_pendingStopMessage, where),
                        consoleInfoColor());
      m_pendingStopMessage.clear();
    }

    m_callStackTree->blockSignals(true);
    m_callStackTree->setCurrentItem(m_callStackTree->topLevelItem(activeIndex));
    m_callStackTree->blockSignals(false);
    setCurrentFrame(activeFrame.id);

    const QFileInfo activeSource(
        workspaceDir.absoluteFilePath(activeFrame.source.path));
    if (!activeFrame.source.path.isEmpty() && activeFrame.line > 0 &&
        activeSource.isFile()) {
      emit locationClicked(activeSource.canonicalFilePath(), activeFrame.line,
                           activeFrame.column);
      emit executionLocationChanged(activeSource.canonicalFilePath(),
                                    activeFrame.line);
    } else {
      emit executionLocationChanged(QString(), 0);
    }

    WatchManager::instance().evaluateAll(activeFrame.id);
  }
  if (!m_pendingStopMessage.isEmpty()) {
    appendConsoleLine(m_pendingStopMessage, consoleInfoColor());
    m_pendingStopMessage.clear();
  }

  updateToolbarState();
  updateSectionSummaries();
}

void DebugPanel::onScopesReceived(int frameId, const QList<DapScope> &scopes) {

  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_stepInProgress || frameId != m_currentFrameId) {
    return;
  }

  rememberVariableExpansion();
  m_nativeArrayRequests.clear();
  resetVariablesTree();

  QList<int> eagerScopeRefs;
  for (const DapScope &scope : scopes) {
    if (scope.variablesReference <= 0 || scope.expensive) {
      continue;
    }
    const QString lowered = scope.name.trimmed().toLower();
    if (lowered.contains("register") || lowered.contains("local")) {
      continue;
    }

    if (lowered.contains("argument") || lowered == QLatin1String("args")) {
      eagerScopeRefs.append(scope.variablesReference);
      break;
    }
  }
  if (eagerScopeRefs.isEmpty()) {
    for (const DapScope &scope : scopes) {
      if (scope.variablesReference <= 0 || scope.expensive) {
        continue;
      }
      const QString lowered = scope.name.trimmed().toLower();
      if (lowered.contains("register") || lowered.contains("local")) {
        continue;
      }
      eagerScopeRefs.append(scope.variablesReference);
      break;
    }
  }
  int eagerLoadsRemaining = MAX_EAGER_SCOPE_LOADS;
  for (const DapScope &scope : scopes) {
    const QString lowered = scope.name.trimmed().toLower();
    const bool registerScope = lowered.contains("register");
    const bool localScope = lowered.contains("local");
    const bool autoLoadScope =
        eagerScopeRefs.contains(scope.variablesReference) &&
        eagerLoadsRemaining > 0;
    const bool shouldLoadLocals =
        localScope && !scope.expensive && !registerScope;
    const bool shouldLoadScopeVariables =
        shouldLoadLocals ||
        (!scope.expensive && !registerScope && !localScope && autoLoadScope);
    const bool deferScope = !shouldLoadScopeVariables;

    QTreeWidgetItem *scopeItem = new QTreeWidgetItem();
    scopeItem->setText(0, scope.name);
    scopeItem->setData(0, Qt::UserRole, scope.variablesReference);
    scopeItem->setFirstColumnSpanned(true);

    QFont font = scopeItem->font(0);
    font.setBold(true);
    scopeItem->setFont(0, font);

    if (scope.variablesReference > 0 &&
        (localScope || shouldLoadScopeVariables)) {
      scopeItem->setExpanded(true);
    }

    m_variablesTree->addTopLevelItem(scopeItem);

    if (scope.variablesReference > 0) {
      if (shouldLoadScopeVariables) {
        m_variableRefToItem[scope.variablesReference] = scopeItem;
        m_pendingScopeVariableLoads.insert(scope.variablesReference);
        m_pendingVariableRequests.insert(scope.variablesReference);
        m_dapClient->getVariables(scope.variablesReference);
        if (!localScope) {
          --eagerLoadsRemaining;
        }
      } else if (deferScope) {
        scopeItem->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
      }
    }
  }

  if (m_pendingScopeVariableLoads.isEmpty()) {
    fitVariablesNameColumn();
  }
  updateSectionSummaries();
}

void DebugPanel::resetVariablesTree() {
  m_variablesTree->clear();
  m_variableRefToItem.clear();
  m_pendingTreeSummaries.clear();
  m_pendingScopeVariableLoads.clear();
  m_pendingVariableRequests.clear();
  clearLocalsFallbackState();
}

// Both maps hold plain pointers, so an item must leave them before it goes.
void DebugPanel::forgetVariableChildren(QTreeWidgetItem *parent) {
  for (int i = 0; i < parent->childCount(); ++i) {
    QTreeWidgetItem *child = parent->child(i);
    const int reference = child->data(0, Qt::UserRole).toInt();
    if (m_variableRefToItem.value(reference) == child) {
      m_variableRefToItem.remove(reference);
      m_pendingVariableRequests.remove(reference);
    }
    if (m_pendingTreeSummaries.value(reference) == child) {
      m_pendingTreeSummaries.remove(reference);
    }
    forgetVariableChildren(child);
  }
}

void DebugPanel::onVariablesReceived(int variablesReference,
                                     const QList<DapVariable> &variables) {
  m_pendingVariableRequests.remove(variablesReference);

  if (QTreeWidgetItem *watchChild =
          m_watchChildRequests.take(variablesReference)) {
    populateWatchChildren(watchChild, variables, true);
  }

  const auto summaryFor = m_pendingTreeSummaries.find(variablesReference);
  if (summaryFor != m_pendingTreeSummaries.end()) {
    QTreeWidgetItem *aggregateItem = summaryFor.value();
    m_pendingTreeSummaries.erase(summaryFor);
    aggregateItem->setText(1, previewForVariables(variables));
  }

  QTreeWidgetItem *parentItem = m_variableRefToItem.value(variablesReference);
  if (!parentItem) {
    return;
  }

  forgetVariableChildren(parentItem);
  qDeleteAll(parentItem->takeChildren());

  for (const DapVariable &var : variables) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setText(0, var.name);
    item->setText(
        1, DebugValueFormatter::summary(DebugValueFormatter::withGLSymbol(
               var.name, var.type, var.value)));
    item->setText(2, var.type);
    item->setData(0, Qt::UserRole, var.variablesReference);
    item->setData(
        0, Qt::UserRole + 1,
        var.evaluateName.isEmpty()
            ? nativeChildExpression(expressionForVariableItem(parentItem),
                                    parentItem->text(2), var.name)
            : var.evaluateName);
    item->setData(0, Qt::UserRole + 2, var.memoryReference);
    item->setData(0, Qt::UserRole + 3, variablesReference);
    item->setData(0, Qt::UserRole + 4, var.value);
    item->setData(0, Qt::UserRole + 5, var.indexedVariables);
    item->setData(0, Qt::UserRole + 6, var.namedVariables);
    item->setData(0, Qt::UserRole + 10, var.hasIndexedVariables);
    item->setData(0, Qt::UserRole + 11, var.hasNamedVariables);
    item->setIcon(0, variableIcon(var));

    QString path = var.name;
    for (QTreeWidgetItem *ancestor = parentItem; ancestor;
         ancestor = ancestor->parent()) {
      path.prepend(ancestor->text(0) + QLatin1Char('/'));
    }
    const auto previous = m_previousVariableValues.constFind(path);
    if (previous != m_previousVariableValues.constEnd() &&
        previous.value() != var.value) {
      item->setForeground(1, m_themeInitialized ? m_theme.warningColor
                                                : item->foreground(1));
    }
    m_previousVariableValues.insert(path, var.value);

    QStringList tip;
    tip << var.name;
    if (!var.value.isEmpty()) {
      tip << DebugValueFormatter::format(var.value);
    }
    if (!var.type.isEmpty()) {
      tip << QStringLiteral("(%1)").arg(var.type);
    }
    const QString tipText = tip.join(QLatin1Char('\n'));
    for (int column = 0; column < 3; ++column) {
      item->setToolTip(column, tipText);
    }

    if (var.variablesReference > 0) {
      item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }

    parentItem->addChild(item);
    if (var.variablesReference > 0 &&
        m_expandedVariablePaths.contains(variableItemPath(item))) {
      item->setExpanded(true);
    }
  }

  if (!parentItem->parent()) {
    const QString scopeName = parentItem->text(0).trimmed().toLower();
    if (!scopeName.contains(QLatin1String("global")) &&
        !scopeName.contains(QLatin1String("register")) &&
        !scopeName.contains(QLatin1String("static"))) {
      if (supportsNativeBuffers())
        m_graphicsPanel->suggestInputs(variables);
      for (const DapVariable &var : variables) {
        if (!var.name.isEmpty() && !var.value.isEmpty() &&
            !var.name.startsWith(QLatin1Char('['))) {
          m_inlineValues.insert(var.name, inlineValueText(var));
        }
      }
      publishInlineValues();
    }
  }

  requestAggregatePreviews(variables, parentItem);

  bool requestedLocalFallback = false;
  if (variables.isEmpty() && !parentItem->parent()) {
    const QString scopeName = parentItem->text(0).trimmed().toLower();
    if (scopeName.contains(QLatin1String("local")) &&
        hasLocalsFallbackCommand()) {
      requestLocalsFallback(variablesReference);
      requestedLocalFallback = true;
    }
  }

  if (!requestedLocalFallback) {
    parentItem->setExpanded(true);
  }

  m_pendingScopeVariableLoads.remove(variablesReference);

  projectNativePointerArrays();
  QTimer::singleShot(0, this, [this]() { fitVariablesNameColumn(); });
  updateSectionSummaries();
}

void DebugPanel::requestLocalsFallback(int scopeVariablesReference) {
  if (scopeVariablesReference <= 0) {
    return;
  }

  QTreeWidgetItem *scopeItem =
      m_variableRefToItem.value(scopeVariablesReference);
  if (!scopeItem) {
    return;
  }

  if (!m_dapClient || m_dapClient->state() != DapClient::State::Stopped ||
      m_currentFrameId < 0) {
    showLocalsFallbackMessage(scopeVariablesReference,
                              tr("<locals unavailable in current state>"));
    return;
  }

  if (m_localsFallbackPending) {
    return;
  }

  while (scopeItem->childCount() > 0) {
    delete scopeItem->takeChild(0);
  }

  QTreeWidgetItem *loadingItem = new QTreeWidgetItem();
  loadingItem->setText(0, tr("<loading locals...>"));
  loadingItem->setFirstColumnSpanned(true);
  loadingItem->setForeground(0, consoleMutedColor());
  scopeItem->addChild(loadingItem);
  scopeItem->setExpanded(true);

  const DebugEvaluateRequest localsRequest =
      DebugExpressionTranslator::localsFallbackRequest(
          m_dapClient ? m_dapClient->adapterId() : QString(),
          m_dapClient ? m_dapClient->adapterType() : QString());
  const QString baseExpr = localsRequest.expression.trimmed();
  if (baseExpr.isEmpty()) {
    showLocalsFallbackMessage(scopeVariablesReference,
                              tr("<locals fallback unavailable for debugger>"));
    return;
  }

  const QString evalContext = localsRequest.context.isEmpty()
                                  ? QStringLiteral("repl")
                                  : localsRequest.context;

  m_localsFallbackPending = true;
  m_localsFallbackFrameId = m_currentFrameId;
  m_localsFallbackScopeRef = scopeVariablesReference;
  m_localsFallbackRequestSeq =
      m_dapClient->evaluate(baseExpr, m_currentFrameId, evalContext);
}

bool DebugPanel::hasLocalsFallbackCommand() const {
  if (!m_dapClient) {
    return false;
  }

  const DebugEvaluateRequest localsRequest =
      DebugExpressionTranslator::localsFallbackRequest(
          m_dapClient->adapterId(), m_dapClient->adapterType());
  return !localsRequest.expression.trimmed().isEmpty();
}

void DebugPanel::populateLocalsFromGdbEvaluate(int scopeVariablesReference,
                                               const QString &rawResult) {
  QTreeWidgetItem *scopeItem =
      m_variableRefToItem.value(scopeVariablesReference);
  if (!scopeItem) {
    return;
  }

  while (scopeItem->childCount() > 0) {
    delete scopeItem->takeChild(0);
  }

  const QList<QPair<QString, QString>> entries =
      parseInfoLocalsOutput(rawResult);
  if (entries.isEmpty()) {
    showLocalsFallbackMessage(scopeVariablesReference,
                              tr("<no locals available at this location>"));
    return;
  }

  for (const auto &entry : entries) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setText(0, entry.first);
    item->setText(1, entry.second);
    item->setIcon(0, style()->standardIcon(QStyle::SP_FileIcon));
    scopeItem->addChild(item);
  }

  scopeItem->setExpanded(true);
  QTimer::singleShot(0, this, [this]() { fitVariablesNameColumn(); });
}

void DebugPanel::showLocalsFallbackMessage(int scopeVariablesReference,
                                           const QString &message,
                                           bool isError) {
  QTreeWidgetItem *scopeItem =
      m_variableRefToItem.value(scopeVariablesReference);
  if (!scopeItem) {
    return;
  }

  while (scopeItem->childCount() > 0) {
    delete scopeItem->takeChild(0);
  }

  QTreeWidgetItem *hintItem = new QTreeWidgetItem();
  hintItem->setText(0, message);
  hintItem->setFirstColumnSpanned(true);
  hintItem->setForeground(0,
                          isError ? consoleErrorColor() : consoleMutedColor());
  scopeItem->addChild(hintItem);
  scopeItem->setExpanded(true);
}

void DebugPanel::clearLocalsFallbackState() {
  m_localsFallbackPending = false;
  m_localsFallbackFrameId = -1;
  m_localsFallbackScopeRef = 0;
  m_localsFallbackRequestSeq = 0;
}

void DebugPanel::onOutputReceived(const DapOutputEvent &event) {

  if (event.category == QLatin1String("telemetry")) {
    return;
  }

  QString output = event.output;
  const bool programOutput = event.category == QLatin1String("stdout") ||
                             event.category == QLatin1String("stderr");
  // GDB sends its banner as "stdout".
  if (event.category != QLatin1String("stderr") &&
      event.category != QLatin1String("important")) {
    output = DebugOutputFilter::withoutAdapterChatter(output);
    if (output.isEmpty()) {
      return;
    }
  }

  QColor color = palette().color(QPalette::Text);
  if (event.category == "stderr") {
    color = consoleErrorColor();
  } else if (event.category == "important") {
    color = consoleInfoColor();
  }
  // A program may write a line in several pieces.
  appendConsoleText(output, color, false, !programOutput);
}

void DebugPanel::onExceptionInfoReceived(int threadId,
                                         const DapExceptionInfo &info) {
  if (m_currentThreadId > 0 && threadId > 0 && threadId != m_currentThreadId) {
    return;
  }

  QString title = info.exceptionId;

  const int noteIndex = title.indexOf(QStringLiteral(" (note:"));
  if (noteIndex > 0) {
    title.truncate(noteIndex);
  }
  appendConsoleLine(QString("%1: %2").arg(title, info.details.message.isEmpty()
                                                     ? info.description
                                                     : info.details.message),
                    consoleErrorColor(), true);

  const QString stackTrace = info.details.stackTrace.trimmed();
  if (!stackTrace.isEmpty()) {
    const QStringList lines = stackTrace.split('\n');
    const int maxLines = 30;
    for (int i = 0; i < lines.size() && i < maxLines; ++i) {
      appendConsoleLine(lines[i], consoleErrorColor());
    }
    if (lines.size() > maxLines) {
      appendConsoleLine(tr("… %1 more frames").arg(lines.size() - maxLines),
                        consoleMutedColor());
    }
  }

  for (const DapExceptionDetails &inner : info.details.innerExceptions) {
    appendConsoleLine(
        tr("Caused by %1: %2")
            .arg(inner.typeName.isEmpty() ? tr("exception") : inner.typeName,
                 inner.message),
        consoleErrorColor());
  }

  if (!info.details.typeName.isEmpty() && !info.exceptionId.isEmpty() &&
      info.details.typeName != info.exceptionId) {
    appendConsoleLine(tr("Type: %1").arg(info.details.typeName),
                      consoleMutedColor());
  }
}

void DebugPanel::onCallStackItemClicked(QTreeWidgetItem *item, int column) {
  Q_UNUSED(column);
  if (!item || !m_dapClient ||
      m_dapClient->state() != DapClient::State::Stopped || m_stepInProgress) {
    return;
  }

  int frameId = item->data(0, Qt::UserRole).toInt();
  QString filePath = item->data(0, Qt::UserRole + 1).toString();
  int line = item->data(0, Qt::UserRole + 2).toInt();
  int col = item->data(0, Qt::UserRole + 3).toInt();

  setCurrentFrame(frameId);
  WatchManager::instance().evaluateAll(frameId);

  if (!filePath.isEmpty() && line > 0) {
    emit locationClicked(filePath, line, col);
    emit executionLocationChanged(filePath, line);
  } else {
    emit executionLocationChanged(QString(), 0);
  }
}

void DebugPanel::onVariableItemExpanded(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }

  if (!item->parent()) {
    const QString scopeName = item->text(0).trimmed().toLower();
    if (scopeName.contains(QLatin1String("local"))) {
      const int localScopeRef = item->data(0, Qt::UserRole).toInt();
      if (localScopeRef > 0 && item->childCount() == 0) {
        if (m_dapClient && !m_pendingVariableRequests.contains(localScopeRef)) {
          m_variableRefToItem[localScopeRef] = item;
          m_pendingVariableRequests.insert(localScopeRef);
          m_dapClient->getVariables(localScopeRef);
        }
      }
      return;
    }
  }

  int varRef = item->data(0, Qt::UserRole).toInt();

  if (varRef > 0 && item->childCount() == 0 && m_dapClient &&
      !m_pendingVariableRequests.contains(varRef)) {
    m_variableRefToItem[varRef] = item;
    m_pendingVariableRequests.insert(varRef);
    m_dapClient->getVariables(varRef);
  }
}

void DebugPanel::onBreakpointItemDoubleClicked(QTreeWidgetItem *item,
                                               int column) {
  if (!item) {
    return;
  }

  const QString kind = item->data(0, Qt::UserRole + 4).toString();
  if (kind == QLatin1String("function") || kind == QLatin1String("exception") ||
      kind == QLatin1String("data")) {
    return;
  }

  QString filePath = item->data(0, Qt::UserRole).toString();
  int line = item->data(0, Qt::UserRole + 1).toInt();

  // Double-clicking the details edits them; anywhere else opens the line.
  if (column == 2 && !filePath.isEmpty()) {
    BreakpointEditorDialog::editAt(filePath, line,
                                   BreakpointEditorDialog::Focus::Condition,
                                   m_theme, this);
    return;
  }
  if (!filePath.isEmpty()) {
    emit locationClicked(filePath, line, 0);
  }
}

void DebugPanel::onBreakpointItemChanged(QTreeWidgetItem *item, int column) {
  if (!item || column != 0) {
    return;
  }

  const QString kind = item->data(0, Qt::UserRole + 4).toString();
  if (kind == QLatin1String("function")) {
    const int functionBreakpointId = item->data(0, Qt::UserRole + 2).toInt();
    if (functionBreakpointId <= 0) {
      return;
    }
    BreakpointManager::instance().setFunctionBreakpointEnabled(
        functionBreakpointId, item->checkState(0) == Qt::Checked);
    return;
  }

  if (kind == QLatin1String("data")) {
    const int dataId = item->data(0, Qt::UserRole + 2).toInt();
    if (dataId > 0) {
      BreakpointManager::instance().setDataBreakpointEnabled(
          dataId, item->checkState(0) == Qt::Checked);
    }
    return;
  }

  if (kind == QLatin1String("exception")) {
    const QString filterId = item->data(0, Qt::UserRole + 5).toString();
    if (filterId.isEmpty()) {
      return;
    }
    QStringList filters =
        BreakpointManager::instance().enabledExceptionFilters();
    if (item->checkState(0) == Qt::Checked) {
      if (!filters.contains(filterId)) {
        filters.append(filterId);
      }
    } else {
      filters.removeAll(filterId);
    }
    BreakpointManager::instance().setExceptionBreakpoints(filters);
    return;
  }

  const int breakpointId = item->data(0, Qt::UserRole + 2).toInt();
  if (breakpointId <= 0) {
    return;
  }

  const bool enabled = item->checkState(0) == Qt::Checked;
  Breakpoint breakpoint =
      BreakpointManager::instance().breakpoint(breakpointId);
  if (breakpoint.id <= 0 || breakpoint.enabled == enabled) {
    return;
  }

  BreakpointManager::instance().setEnabled(breakpointId, enabled);
}

void DebugPanel::onBreakpointsContextMenuRequested(const QPoint &pos) {
  QTreeWidgetItem *item = m_breakpointsTree->itemAt(pos);
  QMenu menu(this);

  QAction *clearAllAction = nullptr;
  if (!item) {
    QAction *addFunctionAction =
        menu.addAction(tr("Add Function Breakpoint..."));
    clearAllAction = menu.addAction(tr("Clear All Breakpoints"));
    QAction *chosen = menu.exec(m_breakpointsTree->mapToGlobal(pos));
    if (chosen == addFunctionAction && m_addFunctionBreakpointButton) {
      m_addFunctionBreakpointButton->click();
    } else if (chosen == clearAllAction) {
      BreakpointManager::instance().clearAll();
    }
    return;
  } else {
    const QString kind = item->data(0, Qt::UserRole + 4).toString();
    const int breakpointId = item->data(0, Qt::UserRole + 2).toInt();
    if (kind == QLatin1String("function")) {
      const QList<FunctionBreakpoint> functionBreakpoints =
          BreakpointManager::instance().allFunctionBreakpoints();
      FunctionBreakpoint breakpoint;
      for (const FunctionBreakpoint &candidate : functionBreakpoints) {
        if (candidate.id == breakpointId) {
          breakpoint = candidate;
          break;
        }
      }
      if (breakpoint.id <= 0) {
        return;
      }

      QAction *toggleEnabledAction =
          menu.addAction(breakpoint.enabled ? tr("Disable Function Breakpoint")
                                            : tr("Enable Function Breakpoint"));
      QAction *removeAction = menu.addAction(tr("Remove Function Breakpoint"));
      QAction *chosen = menu.exec(m_breakpointsTree->mapToGlobal(pos));
      if (chosen == toggleEnabledAction) {
        BreakpointManager::instance().setFunctionBreakpointEnabled(
            breakpointId, !breakpoint.enabled);
      } else if (chosen == removeAction) {
        BreakpointManager::instance().removeFunctionBreakpoint(breakpointId);
      }
      return;
    }

    if (kind == QLatin1String("data")) {
      QAction *removeAction = menu.addAction(tr("Remove Data Breakpoint"));
      QAction *chosen = menu.exec(m_breakpointsTree->mapToGlobal(pos));
      if (chosen == removeAction) {
        BreakpointManager::instance().removeDataBreakpoint(breakpointId);
      }
      return;
    }

    if (kind == QLatin1String("exception")) {
      const QString filterId = item->data(0, Qt::UserRole + 5).toString();
      if (filterId.isEmpty()) {
        return;
      }
      const bool enabled = item->checkState(0) == Qt::Checked;
      QAction *toggleEnabledAction =
          menu.addAction(enabled ? tr("Disable Exception Breakpoint")
                                 : tr("Enable Exception Breakpoint"));
      QAction *chosen = menu.exec(m_breakpointsTree->mapToGlobal(pos));
      if (chosen == toggleEnabledAction) {
        item->setCheckState(0, enabled ? Qt::Unchecked : Qt::Checked);
      }
      return;
    }

    Breakpoint breakpoint =
        BreakpointManager::instance().breakpoint(breakpointId);
    if (breakpoint.id <= 0) {
      return;
    }

    QAction *goToAction = menu.addAction(tr("Go to Source"));
    QAction *toggleEnabledAction =
        menu.addAction(breakpoint.enabled ? tr("Disable Breakpoint")
                                          : tr("Enable Breakpoint"));
    menu.addSeparator();
    QAction *editAction = menu.addAction(tr("Edit Breakpoint..."));
    QAction *clearMetadataAction =
        menu.addAction(tr("Clear Condition and Logpoint"));
    clearMetadataAction->setEnabled(!breakpoint.condition.isEmpty() ||
                                    !breakpoint.hitCondition.isEmpty() ||
                                    !breakpoint.logMessage.isEmpty());
    menu.addSeparator();
    QAction *removeAction = menu.addAction(tr("Remove Breakpoint"));

    QAction *chosen = menu.exec(m_breakpointsTree->mapToGlobal(pos));
    if (!chosen) {
      return;
    }

    if (chosen == goToAction) {
      emit locationClicked(breakpoint.filePath, breakpoint.line,
                           breakpoint.column);
      return;
    }

    if (chosen == toggleEnabledAction) {
      BreakpointManager::instance().setEnabled(breakpointId,
                                               !breakpoint.enabled);
      return;
    }

    if (chosen == editAction) {
      BreakpointEditorDialog::editAt(breakpoint.filePath, breakpoint.line,
                                     BreakpointEditorDialog::Focus::Condition,
                                     m_theme, this);
      return;
    }

    if (chosen == clearMetadataAction) {
      BreakpointManager::instance().setCondition(breakpointId, QString());
      BreakpointManager::instance().setHitCondition(breakpointId, QString());
      BreakpointManager::instance().setLogMessage(breakpointId, QString());
      return;
    }

    if (chosen == removeAction) {
      BreakpointManager::instance().removeBreakpoint(breakpointId);
      return;
    }

    return;
  }
}

void DebugPanel::onConsoleInput() {
  QString expr = m_consoleInput->text().trimmed();
  if (expr.isEmpty()) {
    return;
  }

  if (m_consoleHistory.isEmpty() || m_consoleHistory.last() != expr) {
    m_consoleHistory.append(expr);
  }
  m_consoleHistoryIndex = m_consoleHistory.size();
  m_consoleHistoryDraft.clear();

  m_consoleInput->clear();

  m_consoleInput->setFocus();

  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    const QList<DebugEvaluateRequest> attempts =
        DebugExpressionTranslator::buildConsoleEvaluationPlan(
            expr, m_dapClient->adapterId(), m_dapClient->adapterType());
    if (attempts.isEmpty()) {
      appendConsoleLine(tr("Cannot evaluate: expression is empty"),
                        consoleErrorColor());
      return;
    }

    appendConsoleLine(QString("> %1").arg(expr), consoleMutedColor());
    PendingConsoleEvaluation pending;
    pending.userExpression = expr;
    pending.attempts = attempts;
    pending.activeAttemptIndex = 0;
    pending.activeRequestSeq = 0;
    m_pendingConsoleEvaluations.append(pending);
    dispatchPendingConsoleEvaluation(m_pendingConsoleEvaluations.size() - 1);
  } else {
    appendConsoleLine(QString("> %1").arg(expr), consoleMutedColor());
    appendConsoleLine(tr("Cannot evaluate: not stopped at breakpoint"),
                      consoleErrorColor());
  }
}

void DebugPanel::updateToolbarState() {
  const bool native = supportsNativeBuffers();
  if (!native && m_graphicsTab->isChecked())
    setCurrentInspectorTab(1);
  m_graphicsTab->setVisible(native);

  DapClient::State state =
      m_dapClient ? m_dapClient->state() : DapClient::State::Disconnected;

  const bool isDebugging = (state == DapClient::State::Running ||
                            state == DapClient::State::Stopped);
  const bool isStopped = (state == DapClient::State::Stopped &&
                          activeThreadId() > 0 && !m_stepInProgress);
  const bool isRunning =
      (state == DapClient::State::Running || m_stepInProgress);
  const bool isStarting = state == DapClient::State::Connecting ||
                          state == DapClient::State::Initializing;
  const bool canStart = !isRunning && !isStarting;
  const bool canStop = isDebugging || isStarting;

  m_continueAction->setEnabled(canStart);
  m_pauseAction->setEnabled(isRunning && isDebugging);
  m_stepOverAction->setEnabled(isStopped);
  m_stepIntoAction->setEnabled(isStopped);
  m_stepOutAction->setEnabled(isStopped);
  m_restartAction->setEnabled(isDebugging);
  m_stopAction->setEnabled(canStop);

  if (isDebugging) {
    m_continueAction->setText(tr("Continue"));
    m_continueAction->setToolTip(tr("Continue execution (F5)"));
    m_continueAction->setStatusTip(tr("Continue execution (F5)"));
  } else {
    m_continueAction->setText(tr("Start"));
    m_continueAction->setToolTip(tr("Start debugging (F5)"));
    m_continueAction->setStatusTip(tr("Start debugging (F5)"));
  }

  if (m_debugStatusLabel) {
    QString statusText;
    QString statusDetail;
    QString statusKind = QStringLiteral("ready");
    switch (state) {
    case DapClient::State::Disconnected:
    case DapClient::State::Ready:
    case DapClient::State::Terminated:
      statusText = tr("Ready");
      statusKind = QStringLiteral("ready");
      break;
    case DapClient::State::Connecting:
    case DapClient::State::Initializing:
      statusText = tr("Starting debugger");
      statusKind = QStringLiteral("starting");
      break;
    case DapClient::State::Running:
      statusText = m_stepInProgress ? tr("Stepping") : tr("Running");
      statusKind = QStringLiteral("running");
      break;
    case DapClient::State::Stopped: {

      QString location;
      for (const DapStackFrame &frame : m_stackFrames) {
        if (!frame.source.name.isEmpty()) {
          location =
              tr("Paused · %1:%2").arg(frame.source.name).arg(frame.line);
          statusDetail = tr("Paused at %1 · %2:%3")
                             .arg(frame.name, frame.source.name)
                             .arg(frame.line);
          break;
        }
      }
      statusText = location.isEmpty() ? tr("Paused") : location;
      statusKind = QStringLiteral("paused");
      break;
    }
    case DapClient::State::Error:
      statusText = tr("Debugger error");
      statusKind = QStringLiteral("error");
      break;
    }
    m_debugStatusText = statusText;
    applyDebugStatusText();
    m_debugStatusLabel->setToolTip(statusDetail.isEmpty() ? statusText
                                                          : statusDetail);
    if (m_debugStatusLabel->property("statusKind").toString() != statusKind) {
      m_debugStatusLabel->setProperty("statusKind", statusKind);
      m_debugStatusLabel->style()->unpolish(m_debugStatusLabel);
      m_debugStatusLabel->style()->polish(m_debugStatusLabel);
      m_debugStatusLabel->update();
    }
  }

  updateConsoleInputAffordances();
}

int DebugPanel::activeThreadId() const {
  if (m_currentThreadId > 0) {
    return m_currentThreadId;
  }
  if (!m_threads.isEmpty()) {
    return m_threads.first().id;
  }
  return 0;
}

void DebugPanel::refreshBreakpointList() {
  const QSignalBlocker blocker(m_breakpointsTree);
  m_breakpointsTree->clear();

  const QColor breakpointColor = m_theme.debugBreakpointColor.isValid()
                                     ? m_theme.debugBreakpointColor
                                     : QColor("#e5534b");
  const QColor disabledColor = consoleMutedColor();
  QList<Breakpoint> breakpoints =
      BreakpointManager::instance().allBreakpoints();
  std::sort(breakpoints.begin(), breakpoints.end(),
            [](const Breakpoint &a, const Breakpoint &b) {
              if (a.filePath != b.filePath) {
                return a.filePath < b.filePath;
              }
              return a.line < b.line;
            });

  for (const Breakpoint &bp : breakpoints) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable |
                   Qt::ItemIsSelectable | Qt::ItemIsEnabled);

    item->setCheckState(0, bp.enabled ? Qt::Checked : Qt::Unchecked);

    QFileInfo fi(bp.filePath);
    QString location = QString("%1:%2").arg(fi.fileName()).arg(bp.line);
    item->setText(1, location);
    item->setToolTip(1, bp.filePath);

    QStringList details;
    if (bp.isLogpoint && !bp.logMessage.isEmpty()) {
      details.append(QString("log: %1").arg(bp.logMessage));
    }
    if (!bp.condition.isEmpty()) {
      details.append(QString("if %1").arg(bp.condition));
    }
    if (!bp.hitCondition.isEmpty()) {
      details.append(QString("hit: %1").arg(bp.hitCondition));
    }
    item->setText(2, details.join(" | "));

    item->setData(0, Qt::UserRole, bp.filePath);
    item->setData(0, Qt::UserRole + 1, bp.line);
    item->setData(0, Qt::UserRole + 2, bp.id);
    item->setData(0, Qt::UserRole + 4, QStringLiteral("source"));

    // The checkbox enables the breakpoint; the marker shows its kind and
    // whether the debugger bound it (filled) or not yet (ring).
    const bool bound = bp.verified || !m_dapClient;
    const DebugGlyphs::Marker marker =
        bp.isLogpoint ? DebugGlyphs::Marker::Logpoint
        : (!bp.condition.isEmpty() || !bp.hitCondition.isEmpty())
            ? DebugGlyphs::Marker::Conditional
            : DebugGlyphs::Marker::Line;
    item->setIcon(
        1, DebugGlyphs::breakpointMarker(
               marker, bp.enabled ? breakpointColor : disabledColor, bound));
    if (!bp.verificationMessage.isEmpty()) {
      item->setToolTip(0, bp.verificationMessage);
      item->setToolTip(1, bp.verificationMessage);
    } else if (!bound) {
      item->setToolTip(0, tr("Not bound yet: the debugger has not found code "
                             "for this line"));
    }

    if (!bp.verificationMessage.isEmpty()) {
      item->setToolTip(2, bp.verificationMessage);
    }

    m_breakpointsTree->addTopLevelItem(item);
  }

  const QList<FunctionBreakpoint> functionBreakpoints =
      BreakpointManager::instance().allFunctionBreakpoints();
  for (const FunctionBreakpoint &bp : functionBreakpoints) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable |
                   Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    item->setCheckState(0, bp.enabled ? Qt::Checked : Qt::Unchecked);
    item->setText(1, tr("%1()").arg(bp.functionName));
    item->setToolTip(1, tr("Function breakpoint"));
    if (!bp.condition.isEmpty() || !bp.hitCondition.isEmpty()) {
      QStringList details;
      if (!bp.condition.isEmpty()) {
        details.append(QString("if %1").arg(bp.condition));
      }
      if (!bp.hitCondition.isEmpty()) {
        details.append(QString("hit: %1").arg(bp.hitCondition));
      }
      item->setText(2, details.join(" | "));
    }
    item->setData(0, Qt::UserRole + 2, bp.id);
    item->setData(0, Qt::UserRole + 4, QStringLiteral("function"));
    item->setIcon(1, DebugGlyphs::breakpointMarker(
                         DebugGlyphs::Marker::Function,
                         bp.enabled ? breakpointColor : disabledColor));
    m_breakpointsTree->addTopLevelItem(item);
  }

  const QList<DataBreakpoint> dataBreakpoints =
      BreakpointManager::instance().allDataBreakpoints();
  for (const DataBreakpoint &bp : dataBreakpoints) {
    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable |
                   Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    item->setCheckState(0, bp.enabled ? Qt::Checked : Qt::Unchecked);
    item->setText(1, bp.description.isEmpty() ? bp.dataId : bp.description);
    item->setText(2, tr("when the value changes (%1)").arg(bp.accessType));
    item->setData(0, Qt::UserRole + 2, bp.id);
    item->setData(0, Qt::UserRole + 4, QStringLiteral("data"));
    item->setIcon(1, DebugGlyphs::breakpointMarker(DebugGlyphs::Marker::Data,
                                                   bp.enabled ? breakpointColor
                                                              : disabledColor));
    m_breakpointsTree->addTopLevelItem(item);
  }

  const QJsonArray exceptionFilters = currentExceptionBreakpointFilters();
  const QStringList enabledExceptionFilters =
      BreakpointManager::instance().enabledExceptionFilters();
  for (const QJsonValue &filterValue : exceptionFilters) {
    const QJsonObject filter = filterValue.toObject();
    const QString filterId = filter["filter"].toString();
    if (filterId.isEmpty()) {
      continue;
    }

    QTreeWidgetItem *item = new QTreeWidgetItem();
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable |
                   Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    item->setCheckState(0, enabledExceptionFilters.contains(filterId)
                               ? Qt::Checked
                               : Qt::Unchecked);
    item->setText(1, filter["label"].toString(filterId));
    item->setText(2, filter["description"].toString().isEmpty()
                         ? tr("exceptions")
                         : filter["description"].toString());
    item->setData(0, Qt::UserRole + 4, QStringLiteral("exception"));
    item->setData(0, Qt::UserRole + 5, filterId);
    const QColor warning = m_theme.warningColor.isValid() ? m_theme.warningColor
                                                          : QColor("#d29922");
    item->setIcon(1, DebugGlyphs::breakpointMarker(
                         DebugGlyphs::Marker::Exception,
                         enabledExceptionFilters.contains(filterId)
                             ? warning
                             : disabledColor));
    m_breakpointsTree->addTopLevelItem(item);
  }

  updateSectionSummaries();
}

void DebugPanel::onThreadSelected(int index) {
  if (index < 0 || !m_dapClient)
    return;

  int threadId = m_threadSelector->itemData(index).toInt();
  if (threadId > 0 && threadId != m_currentThreadId) {
    if (!m_dapClient->selectThread(threadId)) {
      const QSignalBlocker blocker(m_threadSelector);
      m_threadSelector->setCurrentIndex(
          m_threadSelector->findData(m_currentThreadId));
      return;
    }
    onContinued();
    m_currentThreadId = threadId;
    m_threadSelector->setEnabled(true);
    m_dapClient->getStackTrace(m_currentThreadId, 0,
                               MAX_STACK_FRAMES_PER_REFRESH);
  }
}

void DebugPanel::onAddWatch() {
  QString expr = m_watchInput->text().trimmed();
  if (expr.isEmpty())
    return;

  m_watchInput->clear();
  int id = WatchManager::instance().addWatch(expr);

  if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped &&
      m_currentFrameId >= 0) {
    WatchManager::instance().evaluateWatch(id, m_currentFrameId);
  }
}

void DebugPanel::onRemoveWatch() {
  QTreeWidgetItem *item = m_watchTree->currentItem();
  if (!item || item->parent())
    return;

  int watchId = item->data(0, Qt::UserRole).toInt();
  WatchManager::instance().removeWatch(watchId);
}

void DebugPanel::onWatchAdded(const WatchExpression &watch) {
  QTreeWidgetItem *item = new QTreeWidgetItem();
  item->setText(0, watch.expression);
  item->setText(1, watch.value.isEmpty() ? tr("<not evaluated>") : watch.value);
  item->setText(2, watch.type);
  item->setData(0, Qt::UserRole, watch.id);
  item->setData(0, Qt::UserRole + 1, watch.variablesReference);
  item->setData(0, Qt::UserRole + 7, watch.indexedVariables);
  item->setData(0, Qt::UserRole + 8, watch.namedVariables);
  item->setData(0, Qt::UserRole + 9, watch.memoryReference);
  item->setData(0, Qt::UserRole + 10, watch.hasIndexedVariables);
  item->setData(0, Qt::UserRole + 11, watch.hasNamedVariables);

  if (watch.variablesReference > 0) {
    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    item->setExpanded(true);
  }

  m_watchTree->addTopLevelItem(item);
  m_watchIdToItem[watch.id] = item;
  updateSectionSummaries();
}

void DebugPanel::onWatchRemoved(int id) {
  QTreeWidgetItem *item = m_watchIdToItem.take(id);
  m_watchPreviewRequests.remove(id);
  if (item) {
    clearWatchChildren(item);
    delete item;
  }
  updateSectionSummaries();
}

void DebugPanel::onWatchUpdated(const WatchExpression &watch) {
  QTreeWidgetItem *item = m_watchIdToItem.value(watch.id);
  if (!item)
    return;

  const bool wasExpanded = item->isExpanded();
  if (watch.isError) {
    item->setText(1, watch.errorMessage.isEmpty() ? tr("Evaluation failed")
                                                  : watch.errorMessage);
    item->setForeground(1, m_themeInitialized ? m_theme.errorColor
                                              : QColor(Qt::red));
  } else {
    item->setText(
        1, DebugValueFormatter::summary(DebugValueFormatter::withGLSymbol(
               watch.expression, watch.type, watch.value)));
    item->setForeground(1, palette().color(QPalette::Text));
  }
  item->setText(2, watch.type);
  item->setData(0, Qt::UserRole + 4, watch.value);
  item->setToolTip(1, DebugValueFormatter::format(watch.value));
  item->setData(0, Qt::UserRole + 1, watch.variablesReference);
  item->setData(0, Qt::UserRole + 7, watch.indexedVariables);
  item->setData(0, Qt::UserRole + 8, watch.namedVariables);
  item->setData(0, Qt::UserRole + 9, watch.memoryReference);
  item->setData(0, Qt::UserRole + 10, watch.hasIndexedVariables);
  item->setData(0, Qt::UserRole + 11, watch.hasNamedVariables);
  item->setData(0, Qt::UserRole + 12, false);

  clearWatchChildren(item);
  m_watchPreviewRequests.remove(watch.id);
  if (watch.variablesReference > 0 && !watch.isError) {
    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    const bool needsPreview = watch.value.trimmed().isEmpty();
    if (wasExpanded || needsPreview) {
      if (!wasExpanded) {
        m_watchPreviewRequests.insert(watch.id);
      }
      WatchManager::instance().getWatchChildren(watch.id,
                                                watch.variablesReference);
    }
  } else {
    item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
  }
  projectNativePointerArrays();
  updateSectionSummaries();
}

void DebugPanel::onWatchItemExpanded(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }

  const int varRef = item->data(0, Qt::UserRole + 1).toInt();
  if (varRef <= 0 || item->childCount() > 0) {
    return;
  }

  if (!item->parent()) {
    WatchManager::instance().getWatchChildren(
        item->data(0, Qt::UserRole).toInt(), varRef);
  } else if (m_dapClient && m_dapClient->state() == DapClient::State::Stopped) {
    m_watchChildRequests.insert(varRef, item);
    m_dapClient->getVariables(varRef);
  }
}

void DebugPanel::onWatchChildrenReceived(int watchId,
                                         const QList<DapVariable> &children) {
  QTreeWidgetItem *parentItem = m_watchIdToItem.value(watchId);
  if (!parentItem)
    return;

  const bool previewOnly = m_watchPreviewRequests.remove(watchId);
  populateWatchChildren(parentItem, children, !previewOnly);
}

void DebugPanel::clearWatchChildren(QTreeWidgetItem *item) {
  if (!item) {
    return;
  }

  for (auto it = m_watchChildRequests.begin();
       it != m_watchChildRequests.end();) {
    bool isDescendant = false;
    for (QTreeWidgetItem *ancestor = it.value(); ancestor;
         ancestor = ancestor->parent()) {
      if (ancestor == item) {
        isDescendant = true;
        break;
      }
    }
    it = isDescendant ? m_watchChildRequests.erase(it) : std::next(it);
  }

  while (item->childCount() > 0) {
    delete item->takeChild(0);
  }
}

void DebugPanel::populateWatchChildren(QTreeWidgetItem *parentItem,
                                       const QList<DapVariable> &children,
                                       bool expand) {
  if (!parentItem) {
    return;
  }

  clearWatchChildren(parentItem);

  for (const DapVariable &var : children) {
    QTreeWidgetItem *childItem = new QTreeWidgetItem();
    childItem->setText(0, var.name);
    childItem->setText(
        1, DebugValueFormatter::summary(DebugValueFormatter::withGLSymbol(
               var.name, var.type, var.value)));
    childItem->setText(2, var.type);
    childItem->setData(0, Qt::UserRole + 1, var.variablesReference);
    childItem->setData(0, Qt::UserRole + 4, var.value);
    const QString parentExpression =
        parentItem->parent() ? parentItem->data(0, Qt::UserRole + 5).toString()
                             : parentItem->text(0);
    childItem->setData(0, Qt::UserRole + 5,
                       var.evaluateName.isEmpty()
                           ? nativeChildExpression(parentExpression,
                                                   parentItem->text(2),
                                                   var.name)
                           : var.evaluateName);
    childItem->setData(0, Qt::UserRole + 7, var.indexedVariables);
    childItem->setData(0, Qt::UserRole + 8, var.namedVariables);
    childItem->setData(0, Qt::UserRole + 9, var.memoryReference);
    childItem->setData(0, Qt::UserRole + 10, var.hasIndexedVariables);
    childItem->setData(0, Qt::UserRole + 11, var.hasNamedVariables);
    childItem->setToolTip(1, DebugValueFormatter::format(var.value));
    childItem->setIcon(0, variableIcon(var));

    if (var.variablesReference > 0) {
      childItem->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }

    parentItem->addChild(childItem);
  }

  if (parentItem->text(1).trimmed().isEmpty()) {
    parentItem->setText(1, previewForVariables(children));
  }

  if (expand) {
    parentItem->setExpanded(true);
  }
}

void DebugPanel::resetWatchValues() {
  m_watchChildRequests.clear();
  m_watchPreviewRequests.clear();
  for (QTreeWidgetItem *item : std::as_const(m_watchIdToItem)) {
    while (item->childCount() > 0) {
      delete item->takeChild(0);
    }
    item->setText(1, tr("<not evaluated>"));
    item->setText(2, QString());
    item->setData(0, Qt::UserRole + 1, 0);
    item->setData(0, Qt::UserRole + 4, QVariant());
    item->setToolTip(1, QString());
    item->setForeground(1, palette().color(QPalette::Text));
    item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
  }
}

void DebugPanel::onEvaluateResult(int requestSeq,
                                  const DapVariable &evaluatedValue) {
  const auto projection = m_nativeArrayRequests.find(requestSeq);
  if (projection != m_nativeArrayRequests.end()) {
    const NativeArrayRequest pending = projection.value();
    m_nativeArrayRequests.erase(projection);
    auto *tree = pending.watch ? m_watchTree : m_variablesTree;
    auto *item =
        pending.index.isValid() ? tree->itemFromIndex(pending.index) : nullptr;
    if (!item || pending.frameId != m_currentFrameId ||
        item->data(0, Qt::UserRole + (pending.watch ? 1 : 0)).toInt() !=
            pending.originalReference ||
        evaluatedValue.variablesReference <= 0 ||
        !evaluatedValue.hasIndexedVariables)
      return;
    const bool expanded = item->isExpanded();
    if (pending.watch) {
      WatchManager::instance().cancelWatchChildren(
          item->data(0, Qt::UserRole).toInt());
      clearWatchChildren(item);
    } else {
      const int reference = item->data(0, Qt::UserRole).toInt();
      if (m_variableRefToItem.value(reference) == item)
        m_variableRefToItem.remove(reference);
      m_pendingTreeSummaries.remove(reference);
      m_pendingVariableRequests.remove(reference);
      forgetVariableChildren(item);
      qDeleteAll(item->takeChildren());
    }
    item->setData(0, Qt::UserRole + (pending.watch ? 1 : 0),
                  evaluatedValue.variablesReference);
    item->setData(0, Qt::UserRole + (pending.watch ? 7 : 5),
                  evaluatedValue.indexedVariables);
    item->setData(0, Qt::UserRole + (pending.watch ? 8 : 6), 0);
    item->setData(0, Qt::UserRole + 10, true);
    item->setData(0, Qt::UserRole + 11, false);
    item->setText(1, tr("[%1 rows · %2]")
                         .arg(evaluatedValue.indexedVariables)
                         .arg(pending.lengthExpression));
    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    if (expanded) {
      if (pending.watch) {
        WatchManager::instance().getWatchChildren(
            item->data(0, Qt::UserRole).toInt(),
            evaluatedValue.variablesReference);
      } else {
        m_variableRefToItem.insert(evaluatedValue.variablesReference, item);
        m_pendingVariableRequests.insert(evaluatedValue.variablesReference);
        m_dapClient->getVariables(evaluatedValue.variablesReference);
      }
    }
    return;
  }
  const QString &result = evaluatedValue.value;
  const QString &type = evaluatedValue.type;
  const int variablesReference = evaluatedValue.variablesReference;
  if (m_localsFallbackPending && requestSeq == m_localsFallbackRequestSeq) {
    const int scopeRef = m_localsFallbackScopeRef;
    const bool staleFrame = m_localsFallbackFrameId != m_currentFrameId;
    clearLocalsFallbackState();
    if (!staleFrame) {
      populateLocalsFromGdbEvaluate(scopeRef, result);
    }
    return;
  }

  if (m_hoverRequestSeq > 0 && requestSeq == m_hoverRequestSeq) {
    m_hoverRequestSeq = 0;
    if (m_hoverAnchor && m_hoverAnchor->isVisible()) {
      constexpr int kMaxHoverValueChars = 600;
      constexpr int kHoverLineChars = 100;
      QString value = DebugValueFormatter::withGLSymbol(m_hoverExpression, type,
                                                        result.trimmed());
      if (value.size() > kMaxHoverValueChars) {
        value = value.left(kMaxHoverValueChars) + QStringLiteral("…");
      }
      QStringList lines;
      for (const QString &line : value.split(QLatin1Char('\n'))) {
        for (int offset = 0; offset < line.size() || offset == 0;
             offset += kHoverLineChars) {
          lines.append(line.mid(offset, kHoverLineChars));
          if (line.isEmpty()) {
            break;
          }
        }
      }
      QString html = QStringLiteral("<p style='white-space:pre'><b>%1</b> = %2")
                         .arg(m_hoverExpression.toHtmlEscaped(),
                              lines.join(QLatin1Char('\n')).toHtmlEscaped());
      if (!type.isEmpty()) {
        html += QStringLiteral("  <i>(%1)</i>").arg(type.toHtmlEscaped());
      }
      html += QStringLiteral("</p>");
      QToolTip::showText(m_hoverGlobalPos, html, m_hoverAnchor,
                         m_hoverAnchorRect);
    }
    return;
  }

  const int pendingIndex = findPendingConsoleEvaluationIndex(requestSeq);
  if (pendingIndex < 0) {
    return;
  }
  const QString displayExpression =
      m_pendingConsoleEvaluations.at(pendingIndex).userExpression;
  m_pendingConsoleEvaluations.removeAt(pendingIndex);

  DapVariable value = evaluatedValue;
  value.name = displayExpression;
  value.evaluateName = displayExpression;
  value.value = result;
  value.type = type;
  value.variablesReference = variablesReference;
  m_consoleInspectorAction->setChecked(true);
  m_consoleValueInspector->setValue(value, m_currentFrameId,
                                    arrayLengthExpression(value));
  const QString formatted = DebugValueFormatter::format(
      DebugValueFormatter::withGLSymbol(displayExpression, type, result));
  QString line = displayExpression;
  if (!type.isEmpty())
    line += QString(" (%1)").arg(type);
  line +=
      formatted.contains('\n') ? QStringLiteral(" =\n") : QStringLiteral(" = ");
  line += formatted.isEmpty() && variablesReference > 0
              ? tr("Expandable value — see the value inspector")
              : formatted;
  appendConsoleLine(line, palette().color(QPalette::Text), true);
  // Assignments and calls can change what the other views show.
  static const QRegularExpression changes(
      QStringLiteral(R"(\(|\+\+|--|<<=|>>=|(^|[^=!<>])=($|[^=])|^\s*set\s)"));
  if (changes.match(displayExpression).hasMatch()) {
    refreshAfterChange();
  }
}

void DebugPanel::onEvaluateError(int requestSeq, const QString &expression,
                                 const QString &errorMessage) {
  if (m_nativeArrayRequests.remove(requestSeq))
    return;
  if (m_hoverRequestSeq > 0 && requestSeq == m_hoverRequestSeq) {
    m_hoverRequestSeq = 0;
    return;
  }

  if (m_localsFallbackPending && requestSeq == m_localsFallbackRequestSeq) {
    const int scopeRef = m_localsFallbackScopeRef;
    const bool staleFrame = m_localsFallbackFrameId != m_currentFrameId;
    clearLocalsFallbackState();
    if (!staleFrame) {
      showLocalsFallbackMessage(
          scopeRef, tr("<locals unavailable; use Watches/REPL>"), true);
    }
    return;
  }

  const int pendingIndex = findPendingConsoleEvaluationIndex(requestSeq);
  if (pendingIndex >= 0) {
    PendingConsoleEvaluation &pending =
        m_pendingConsoleEvaluations[pendingIndex];
    const int nextAttempt = pending.activeAttemptIndex + 1;
    if (nextAttempt < pending.attempts.size() &&
        !m_dapClient->evaluationExecutedTarget(requestSeq)) {
      pending.activeAttemptIndex = nextAttempt;
      pending.activeRequestSeq = 0;
      dispatchPendingConsoleEvaluation(pendingIndex);
      return;
    }

    const QString displayExpression = pending.userExpression;
    m_pendingConsoleEvaluations.removeAt(pendingIndex);
    appendConsoleLine(QString("%1: %2").arg(displayExpression, errorMessage),
                      consoleErrorColor(), true);
    return;
  }

  Q_UNUSED(expression);
}

void DebugPanel::appendConsoleLine(const QString &text, const QColor &color,
                                   bool bold) {
  appendConsoleText(text, color, bold, true);
}

void DebugPanel::appendConsoleText(const QString &text, const QColor &color,
                                   bool bold, bool endLine) {
  if (!m_consoleOutput) {
    return;
  }

  QString output = text;
  output.replace("\r\n", "\n");
  output.replace('\r', '\n');
  if (output.size() > MAX_DEBUG_CONSOLE_ENTRY_CHARS) {
    const int truncated = output.size() - MAX_DEBUG_CONSOLE_ENTRY_CHARS;
    output = output.left(MAX_DEBUG_CONSOLE_ENTRY_CHARS);
    output += tr(" ... [truncated %1 chars]").arg(truncated);
  }

  QScrollBar *scrollBar = m_consoleOutput->verticalScrollBar();
  const int previousScroll = scrollBar ? scrollBar->value() : 0;

  QTextCursor cursor(m_consoleOutput->document());
  cursor.movePosition(QTextCursor::End);

  QTextCharFormat format;
  format.setForeground(color);
  format.setBackground(QBrush(Qt::NoBrush));
  format.setFontWeight(bold ? QFont::DemiBold : QFont::Normal);
  // Other messages do not continue a line that the program left open.
  if (endLine && m_consoleLineOpen) {
    cursor.insertBlock();
  }
  cursor.insertText(output, format);
  m_consoleLineOpen = !output.endsWith('\n');
  if (endLine && m_consoleLineOpen) {
    cursor.insertBlock();
    m_consoleLineOpen = false;
  }

  if (m_consoleFollowAction->isChecked()) {
    followConsoleOutput();
  } else if (scrollBar) {
    scrollBar->setValue(previousScroll);
  }
}

void DebugPanel::followConsoleOutput() {
  if (!m_consoleFollowAction || !m_consoleFollowAction->isChecked() ||
      m_consoleFollowQueued)
    return;
  m_consoleFollowQueued = true;
  QTimer::singleShot(0, this, [this]() {
    m_consoleFollowQueued = false;
    if (m_consoleFollowAction->isChecked()) {
      m_consoleOutput->moveCursor(QTextCursor::End);
      m_consoleOutput->verticalScrollBar()->setValue(
          m_consoleOutput->verticalScrollBar()->maximum());
    }
  });
}

int DebugPanel::findPendingConsoleEvaluationIndex(int requestSeq) const {
  if (requestSeq <= 0) {
    return -1;
  }
  for (int i = 0; i < m_pendingConsoleEvaluations.size(); ++i) {
    const PendingConsoleEvaluation &pending = m_pendingConsoleEvaluations.at(i);
    if (pending.activeRequestSeq == requestSeq) {
      return i;
    }
  }
  return -1;
}

void DebugPanel::dispatchPendingConsoleEvaluation(int pendingIndex) {
  if (!m_dapClient || pendingIndex < 0 ||
      pendingIndex >= m_pendingConsoleEvaluations.size()) {
    return;
  }

  PendingConsoleEvaluation &pending = m_pendingConsoleEvaluations[pendingIndex];
  if (pending.activeAttemptIndex < 0 ||
      pending.activeAttemptIndex >= pending.attempts.size()) {
    return;
  }

  const DebugEvaluateRequest &attempt =
      pending.attempts.at(pending.activeAttemptIndex);
  if (attempt.expression.trimmed().isEmpty()) {
    return;
  }

  const QString context =
      attempt.context.isEmpty() ? QStringLiteral("repl") : attempt.context;
  pending.activeRequestSeq = m_dapClient->evaluate(
      attempt.expression, m_currentFrameId, context, true);
}

void DebugPanel::requestAggregatePreviews(const QList<DapVariable> &variables,
                                          QTreeWidgetItem *parentItem) {

  constexpr int kMaxPreviewedChildren = 24;

  if (!m_dapClient || !parentItem || variables.size() > kMaxPreviewedChildren) {
    return;
  }

  for (int i = 0; i < variables.size() && i < parentItem->childCount(); ++i) {
    const DapVariable &var = variables.at(i);
    if (!var.value.trimmed().isEmpty() || var.variablesReference <= 0) {
      continue;
    }
    if (m_pendingTreeSummaries.contains(var.variablesReference) ||
        m_pendingVariableRequests.contains(var.variablesReference)) {
      continue;
    }
    m_pendingTreeSummaries.insert(var.variablesReference, parentItem->child(i));
    m_dapClient->getVariables(var.variablesReference);
  }
}

QString DebugPanel::previewForVariables(const QList<DapVariable> &variables) {
  constexpr int kMaxPreviewParts = 6;

  QStringList parts;
  for (const DapVariable &var : variables) {
    if (parts.size() >= kMaxPreviewParts) {
      parts << QStringLiteral("...");
      break;
    }
    const QString value = var.value.trimmed();
    parts << (value.isEmpty() ? QString("%1 = {...}").arg(var.name)
                              : QString("%1 = %2").arg(var.name, value));
  }
  if (parts.isEmpty()) {
    return QStringLiteral("{}");
  }
  return QString("{%1}").arg(parts.join(QStringLiteral(", ")));
}

QString DebugPanel::emptyStateTextFor(const QTreeWidget *tree) const {
  const DapClient::State state =
      m_dapClient ? m_dapClient->state() : DapClient::State::Disconnected;
  const bool paused = state == DapClient::State::Stopped;
  const bool running = state == DapClient::State::Running;

  if (tree == m_breakpointsTree) {
    return tr("No breakpoints yet.\n"
              "Click in the gutter beside a line number to add one.");
  }
  if (tree == m_watchTree) {
    return tr("No watches yet.\n"
              "Add an expression below to follow it while you step.");
  }
  if (tree == m_callStackTree) {
    if (running) {
      return m_programIoButton->isEnabled()
                 ? tr("Running.\nFor program input and output, open Program "
                      "I/O.\n"
                      "Pause or hit a breakpoint to see the call stack.")
                 : tr("Running.\nPause or hit a breakpoint to see the call "
                      "stack.");
    }
    return paused ? QString()
                  : tr("Not debugging.\nPress F5 to start a debug session.");
  }
  if (tree == m_variablesTree) {
    if (running) {
      return m_programIoButton->isEnabled()
                 ? tr("Running.\nFor program input and output, open Program "
                      "I/O.\n"
                      "Pause or hit a breakpoint to inspect variables.")
                 : tr("Running.\nPause or hit a breakpoint to inspect "
                      "variables.");
    }
    return paused ? QString()
                  : tr("Not debugging.\nPress F5 to start a debug session.");
  }
  return QString();
}

bool DebugPanel::paintTreeEmptyState(QTreeWidget *tree) {
  if (!tree || tree->topLevelItemCount() > 0) {
    return false;
  }
  const QString text = emptyStateTextFor(tree);
  if (text.isEmpty()) {
    return false;
  }

  QPainter painter(tree->viewport());
  painter.fillRect(tree->viewport()->rect(), tree->palette().base());

  const QColor textColor =
      m_themeInitialized ? UIStyleHelper::mutedTextColor(m_theme)
                         : tree->palette().color(QPalette::PlaceholderText);
  painter.setPen(textColor);
  painter.drawText(tree->viewport()->rect().adjusted(24, 0, -24, 0),
                   Qt::AlignCenter | Qt::TextWordWrap, text);
  return true;
}

bool DebugPanel::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_consoleOutput &&
      (event->type() == QEvent::Show || event->type() == QEvent::Resize))
    followConsoleOutput();
  if (watched == m_debugStatusLabel && event->type() == QEvent::Resize) {
    applyDebugStatusText();
  }

  if (event->type() == QEvent::Paint) {
    for (QTreeWidget *tree :
         {m_callStackTree, m_variablesTree, m_watchTree, m_breakpointsTree}) {
      if (tree && watched == tree->viewport()) {
        if (paintTreeEmptyState(tree)) {
          return true;
        }
        break;
      }
    }
  }

  if (watched == m_consoleWindow && event->type() == QEvent::Close) {
    reattachConsole();
    return true;
  }

  if (watched == m_consoleInput && event->type() == QEvent::KeyPress) {
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (keyEvent->key() == Qt::Key_Up) {
      recallConsoleHistory(-1);
      return true;
    }
    if (keyEvent->key() == Qt::Key_Down) {
      recallConsoleHistory(1);
      return true;
    }
    if (keyEvent->key() == Qt::Key_Tab &&
        keyEvent->modifiers() == Qt::NoModifier && m_dapClient &&
        m_dapClient->supportsCompletionsRequest()) {
      requestConsoleCompletions();
      return true;
    }
  }

  if (m_consoleOutput && watched == m_consoleOutput->viewport() &&
      event->type() == QEvent::MouseButtonDblClick) {
    auto *mouseEvent = static_cast<QMouseEvent *>(event);
    const QTextCursor cursor =
        m_consoleOutput->cursorForPosition(mouseEvent->pos());
    navigateToConsoleLocation(cursor.block().text());
  }

  return QWidget::eventFilter(watched, event);
}

void DebugPanel::applyDebugStatusText() {
  if (!m_debugStatusLabel) {
    return;
  }

  constexpr int kMaxStatusTextWidth = 320;
  m_debugStatusLabel->setText(m_debugStatusLabel->fontMetrics().elidedText(
      m_debugStatusText, Qt::ElideRight, kMaxStatusTextWidth));
}

void DebugPanel::fitVariablesNameColumn() {
  if (!m_variablesTree || m_variablesNameColumnUserSized) {
    return;
  }

  m_variablesNameColumnAutofitting = true;
  m_variablesTree->resizeColumnToContents(0);
  const int measured = m_variablesTree->columnWidth(0);

  const int available = qMax(m_variablesTree->viewport()->width(), width());
  const int minWidth = 180;
  const int maxWidth = qMax(minWidth, static_cast<int>(available * 0.55));
  m_variablesTree->setColumnWidth(0, qBound(minWidth, measured, maxWidth));
  m_variablesNameColumnAutofitting = false;
}

QColor DebugPanel::consoleErrorColor() const {
  if (m_themeInitialized) {
    return m_theme.debugErrorColor;
  }
  return ColorContrast::ensure(m_theme.debugErrorColor,
                               palette().color(QPalette::Base),
                               ColorContrast::GlyphRatio);
}

QColor DebugPanel::consoleMutedColor() const {
  if (m_themeInitialized) {
    return UIStyleHelper::mutedTextColor(m_theme);
  }
  QColor muted = palette().color(QPalette::PlaceholderText);
  if (!muted.isValid()) {
    muted = palette().color(QPalette::Mid);
  }
  return muted;
}

QColor DebugPanel::consoleInfoColor() const {
  if (m_themeInitialized) {
    return m_theme.debugRunningColor;
  }
  QColor info = palette().color(QPalette::Link);
  if (!info.isValid()) {
    info = palette().color(QPalette::Highlight);
  }
  return info;
}

QIcon DebugPanel::variableIcon(const DapVariable &var) const {
  if (var.variablesReference > 0) {

    return style()->standardIcon(QStyle::SP_DirIcon);
  } else {

    return style()->standardIcon(QStyle::SP_FileIcon);
  }
}
