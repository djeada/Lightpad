#include "problemspanel.h"
#include "../../diagnostics/diagnosticutils.h"
#include "../uistylehelper.h"
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QHeaderView>
#include <QPushButton>

ProblemsPanel::ProblemsPanel(QWidget *parent)
    : QWidget(parent), m_tree(nullptr), m_statusLabel(nullptr),
      m_emptyStateLabel(nullptr), m_filterCombo(nullptr),
      m_autoRefreshCheckBox(nullptr), m_errorCount(0), m_warningCount(0),
      m_infoCount(0), m_hintCount(0), m_currentFilter(0),
      m_autoRefreshEnabled(true), m_closeButton(nullptr) {
  setupUI();
}

ProblemsPanel::~ProblemsPanel() {}

void ProblemsPanel::setupUI() {
  QVBoxLayout *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  m_header = new QWidget(this);
  QHBoxLayout *headerLayout = new QHBoxLayout(m_header);
  headerLayout->setContentsMargins(8, 4, 8, 4);

  m_titleLabel = new QLabel(tr("Problems"), m_header);
  headerLayout->addWidget(m_titleLabel);

  m_filterCombo = new QComboBox(m_header);
  m_filterCombo->addItem(tr("All"));
  m_filterCombo->addItem(tr("Errors"));
  m_filterCombo->addItem(tr("Warnings"));
  m_filterCombo->addItem(tr("Info"));
  connect(m_filterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, &ProblemsPanel::onFilterChanged);
  headerLayout->addWidget(m_filterCombo);

  // Takes the free space, and gives it up first in a narrow dock.
  m_statusLabel = new QLabel(m_header);
  m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_statusLabel->setMinimumWidth(0);
  m_statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_statusLabel->setObjectName("problemsStatusLabel");
  m_statusLabel->setTextFormat(Qt::RichText);
  headerLayout->addWidget(m_statusLabel, 1);

  m_closeButton = new QPushButton("✕", m_header);
  m_closeButton->setObjectName("problemsCloseButton");
  QPushButton *closeButton = m_closeButton;
  closeButton->setToolTip(tr("Close Problems Panel (Ctrl+Shift+M)"));
  closeButton->setFixedSize(24, 24);
  connect(closeButton, &QPushButton::clicked, this,
          &ProblemsPanel::closeRequested);
  headerLayout->addWidget(closeButton);

  mainLayout->addWidget(m_header);

  auto *treeContainer = new QWidget(this);
  auto *treeLayout = new QVBoxLayout(treeContainer);
  treeLayout->setContentsMargins(0, 0, 0, 0);
  treeLayout->setSpacing(0);

  m_tree = new QTreeWidget(treeContainer);
  m_tree->setObjectName("problemsTree");
  m_tree->setHeaderLabels({tr("Problem"), tr("Location")});
  m_tree->setRootIsDecorated(false);
  m_tree->setAlternatingRowColors(false);

  m_tree->header()->setStretchLastSection(false);
  m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

  connect(m_tree, &QTreeWidget::itemClicked, this,
          &ProblemsPanel::onItemClicked);

  m_emptyStateLabel = new QLabel(treeContainer);
  m_emptyStateLabel->setObjectName("problemsEmptyState");
  m_emptyStateLabel->setAlignment(Qt::AlignCenter);
  m_emptyStateLabel->setText(
      tr("No problems detected.\n"
         "Diagnostics will appear here when issues are found in your code."));
  m_emptyStateLabel->setWordWrap(true);

  treeLayout->addWidget(m_tree);
  treeLayout->addWidget(m_emptyStateLabel);

  mainLayout->addWidget(treeContainer);

  updateCounts();
}

void ProblemsPanel::setDiagnostics(const QString &uri,
                                   const QList<LspDiagnostic> &diagnostics) {
  if (diagnostics.isEmpty()) {
    m_diagnostics.remove(uri);
  } else {
    m_diagnostics[uri] = diagnostics;
  }
  rebuildTree();
}

void ProblemsPanel::clearAll() {
  m_diagnostics.clear();
  rebuildTree();
}

void ProblemsPanel::clearFile(const QString &uri) {
  m_diagnostics.remove(uri);
  rebuildTree();
}

int ProblemsPanel::totalCount() const {
  return m_errorCount + m_warningCount + m_infoCount + m_hintCount;
}

int ProblemsPanel::errorCount() const { return m_errorCount; }

int ProblemsPanel::warningCount() const { return m_warningCount; }

int ProblemsPanel::infoCount() const { return m_infoCount; }

int ProblemsPanel::problemCountForFile(const QString &filePath) const {
  const QList<LspDiagnostic> *diagnostics = findDiagnosticsForFile(filePath);
  return diagnostics ? diagnostics->size() : 0;
}

int ProblemsPanel::errorCountForFile(const QString &filePath) const {
  const QList<LspDiagnostic> *diagnostics = findDiagnosticsForFile(filePath);
  if (!diagnostics) {
    return 0;
  }

  int count = 0;
  for (const auto &diag : *diagnostics) {
    if (diag.severity == LspDiagnosticSeverity::Error) {
      count++;
    }
  }
  return count;
}

int ProblemsPanel::warningCountForFile(const QString &filePath) const {
  const QList<LspDiagnostic> *diagnostics = findDiagnosticsForFile(filePath);
  if (!diagnostics) {
    return 0;
  }

  int count = 0;
  for (const auto &diag : *diagnostics) {
    if (diag.severity == LspDiagnosticSeverity::Warning) {
      count++;
    }
  }
  return count;
}

const QList<LspDiagnostic> *
ProblemsPanel::findDiagnosticsForFile(const QString &filePath) const {

  QString normalizedPath = filePath;
  if (normalizedPath.startsWith("file://")) {
    normalizedPath = DiagnosticUtils::uriToFilePath(normalizedPath);
  }

  for (auto it = m_diagnostics.constBegin(); it != m_diagnostics.constEnd();
       ++it) {
    QString uri = it.key();
    QString uriPath = uri;
    if (uriPath.startsWith("file://")) {
      uriPath = DiagnosticUtils::uriToFilePath(uriPath);
    }

    if (uriPath == normalizedPath || uri == filePath) {
      return &it.value();
    }
  }

  return nullptr;
}

void ProblemsPanel::onItemClicked(QTreeWidgetItem *item, int column) {
  Q_UNUSED(column);

  QString filePath = item->data(0, Qt::UserRole).toString();
  if (filePath.isEmpty())
    return;

  int line = item->data(0, Qt::UserRole + 1).toInt();
  int col = item->data(0, Qt::UserRole + 2).toInt();

  emit problemClicked(filePath, line, col);
}

void ProblemsPanel::onFilterChanged(int index) {
  m_currentFilter = index;
  rebuildTree();
}

void ProblemsPanel::updateCounts() {
  m_errorCount = 0;
  m_warningCount = 0;
  m_infoCount = 0;
  m_hintCount = 0;

  for (const auto &diagList : m_diagnostics) {
    for (const auto &diag : diagList) {
      switch (diag.severity) {
      case LspDiagnosticSeverity::Error:
        m_errorCount++;
        break;
      case LspDiagnosticSeverity::Warning:
        m_warningCount++;
        break;
      case LspDiagnosticSeverity::Information:
        m_infoCount++;
        break;
      case LspDiagnosticSeverity::Hint:
        m_hintCount++;
        break;
      }
    }
  }

  int total = m_errorCount + m_warningCount + m_infoCount + m_hintCount;

  if (total == 0) {
    m_statusLabel->setText(tr("No problems"));
  } else {
    QString errColor = m_theme.diagnosticErrorColor.name();
    QString warnColor = m_theme.diagnosticWarningColor.name();
    QString infoColor = m_theme.diagnosticInfoColor.name();
    QString status = QString("<span style='color:%1;'>&#x26D4; %2</span>"
                             "&nbsp;&nbsp;"
                             "<span style='color:%3;'>&#x26A0; %4</span>"
                             "&nbsp;&nbsp;"
                             "<span style='color:%5;'>&#x2139; %6</span>")
                         .arg(errColor)
                         .arg(m_errorCount)
                         .arg(warnColor)
                         .arg(m_warningCount)
                         .arg(infoColor)
                         .arg(m_infoCount + m_hintCount);
    m_statusLabel->setText(status);
  }

  bool hasProblems = (total > 0);
  if (m_emptyStateLabel) {
    m_emptyStateLabel->setVisible(!hasProblems);
  }
  if (m_tree) {
    m_tree->setVisible(hasProblems);
  }

  emit countsChanged(m_errorCount, m_warningCount, m_infoCount + m_hintCount);
}

void ProblemsPanel::rebuildTree() {
  m_tree->clear();
  updateCounts();

  for (auto it = m_diagnostics.constBegin(); it != m_diagnostics.constEnd();
       ++it) {
    QString uri = it.key();
    const QList<LspDiagnostic> &diagList = it.value();

    QString filePath = uri;
    if (filePath.startsWith("file://")) {
      filePath = DiagnosticUtils::uriToFilePath(filePath);
    }

    if (!m_currentFilePath.isEmpty() && filePath != m_currentFilePath) {
      continue;
    }

    QFileInfo fileInfo(filePath);
    QString fileName = fileInfo.fileName();

    int visibleCount = 0;
    for (const auto &diag : diagList) {
      bool show = (m_currentFilter == 0) ||
                  (m_currentFilter == 1 &&
                   diag.severity == LspDiagnosticSeverity::Error) ||
                  (m_currentFilter == 2 &&
                   diag.severity == LspDiagnosticSeverity::Warning) ||
                  (m_currentFilter == 3 &&
                   (diag.severity == LspDiagnosticSeverity::Information ||
                    diag.severity == LspDiagnosticSeverity::Hint));
      if (show)
        visibleCount++;
    }

    if (visibleCount == 0)
      continue;

    for (const auto &diag : diagList) {
      bool show = (m_currentFilter == 0) ||
                  (m_currentFilter == 1 &&
                   diag.severity == LspDiagnosticSeverity::Error) ||
                  (m_currentFilter == 2 &&
                   diag.severity == LspDiagnosticSeverity::Warning) ||
                  (m_currentFilter == 3 &&
                   (diag.severity == LspDiagnosticSeverity::Information ||
                    diag.severity == LspDiagnosticSeverity::Hint));
      if (!show)
        continue;

      QTreeWidgetItem *diagItem = new QTreeWidgetItem(m_tree);

      QString icon = severityIcon(diag.severity);
      QString message = QString("%1 %2").arg(icon).arg(diag.message);
      diagItem->setText(0, message);
      diagItem->setToolTip(0, diag.message);

      QString location = QString("Ln %1, Col %2")
                             .arg(diag.range.start.line + 1)
                             .arg(diag.range.start.character + 1);
      diagItem->setText(1, location);

      diagItem->setData(0, Qt::UserRole, filePath);
      diagItem->setData(0, Qt::UserRole + 1, diag.range.start.line);
      diagItem->setData(0, Qt::UserRole + 2, diag.range.start.character);
      diagItem->setData(0, Qt::UserRole + 3, static_cast<int>(diag.severity));
      diagItem->setForeground(0, severityColor(diag.severity));
    }
  }
}

QColor ProblemsPanel::severityColor(LspDiagnosticSeverity severity) const {
  switch (severity) {
  case LspDiagnosticSeverity::Error:
    return m_theme.diagnosticErrorColor;
  case LspDiagnosticSeverity::Warning:
    return m_theme.diagnosticWarningColor;
  case LspDiagnosticSeverity::Information:
    return m_theme.diagnosticInfoColor;
  case LspDiagnosticSeverity::Hint:
    return m_theme.diagnosticHintColor;
  }
  return UIStyleHelper::secondaryTextColor(m_theme);
}

QString ProblemsPanel::severityIcon(LspDiagnosticSeverity severity) const {
  switch (severity) {
  case LspDiagnosticSeverity::Error:
    return "⛔";
  case LspDiagnosticSeverity::Warning:
    return "⚠️";
  case LspDiagnosticSeverity::Information:
    return "ℹ️";
  case LspDiagnosticSeverity::Hint:
    return "💡";
  }
  return "";
}

QString ProblemsPanel::severityText(LspDiagnosticSeverity severity) const {
  switch (severity) {
  case LspDiagnosticSeverity::Error:
    return tr("Error");
  case LspDiagnosticSeverity::Warning:
    return tr("Warning");
  case LspDiagnosticSeverity::Information:
    return tr("Info");
  case LspDiagnosticSeverity::Hint:
    return tr("Hint");
  }
  return "";
}

bool ProblemsPanel::isAutoRefreshEnabled() const {
  return m_autoRefreshEnabled;
}

void ProblemsPanel::setAutoRefreshEnabled(bool enabled) {
  m_autoRefreshEnabled = enabled;
  if (m_autoRefreshCheckBox) {
    m_autoRefreshCheckBox->setChecked(enabled);
  }
}

void ProblemsPanel::onFileSaved(const QString &filePath) {
  if (m_autoRefreshEnabled) {
    emit refreshRequested(filePath);
  }
}

void ProblemsPanel::onAutoRefreshToggled(bool checked) {
  m_autoRefreshEnabled = checked;
}

void ProblemsPanel::applyTheme(const Theme &theme) {
  m_theme = theme;
  setObjectName(QStringLiteral("problemsPanel"));
  setStyleSheet(UIStyleHelper::panelStyle(theme, objectName()));
  m_emptyStateLabel->setStyleSheet(UIStyleHelper::emptyStateStyle(theme));
  m_emptyStateLabel->setWordWrap(true);

  if (m_header) {
    m_header->setObjectName(QStringLiteral("problemsHeader"));
    m_header->setStyleSheet(
        UIStyleHelper::panelHeaderStyle(theme, m_header->objectName()));
  }

  if (m_titleLabel) {
    m_titleLabel->setStyleSheet(UIStyleHelper::headingStyle(theme, 13));
  }

  if (m_closeButton) {
    m_closeButton->setStyleSheet(UIStyleHelper::iconButtonStyle(theme));
  }

  if (m_filterCombo) {
    m_filterCombo->setStyleSheet(UIStyleHelper::comboBoxStyle(theme));
  }

  if (m_autoRefreshCheckBox) {
    m_autoRefreshCheckBox->setStyleSheet(UIStyleHelper::checkBoxStyle(theme));
  }

  if (m_statusLabel) {
    m_statusLabel->setStyleSheet(UIStyleHelper::subduedLabelStyle(theme));
  }

  if (m_tree) {
    m_tree->setStyleSheet(UIStyleHelper::treeWidgetStyle(theme));
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
      QTreeWidgetItem *item = m_tree->topLevelItem(i);
      const QVariant severity = item->data(0, Qt::UserRole + 3);
      if (severity.isValid()) {
        item->setForeground(0, severityColor(static_cast<LspDiagnosticSeverity>(
                                   severity.toInt())));
      }
    }
  }

  updateCounts();
}

void ProblemsPanel::clearCurrentFile() {
  if (!m_currentFilePath.isEmpty()) {
    QString uri = m_currentFilePath;
    if (!uri.startsWith("file://")) {
      uri = DiagnosticUtils::filePathToUri(uri);
    }
    clearFile(uri);
  }
}

void ProblemsPanel::copySelectedMessage() {
  if (!m_tree) {
    return;
  }
  QTreeWidgetItem *item = m_tree->currentItem();
  if (!item) {
    return;
  }
  QString text = item->text(0);
  QApplication::clipboard()->setText(text);
}

void ProblemsPanel::setCurrentFilePath(const QString &filePath) {
  if (m_currentFilePath == filePath) {
    return;
  }
  m_currentFilePath = filePath;
  rebuildTree();
}
