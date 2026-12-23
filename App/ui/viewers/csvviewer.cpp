#include "csvviewer.h"
#include "../../theme/colorcontrast.h"
#include "../widgets/flowlayout.h"
#include "viewerreload.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableView>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int kMaxRows = 1000000;
constexpr int kWidthSampleRows = 200;
constexpr int kWidthSampleChars = 80;
constexpr int kMinColumnWidth = 64;
constexpr int kCellPadding = 32;
constexpr int kMaxColumnWidth = 420;
constexpr int kLongCellChars = 100;
constexpr int kWrapRowLimit = 20000;
constexpr int kRowHeight = 26;
constexpr int kDetailsMaxChars = 20000;
constexpr int kFilterDelayMs = 150;
constexpr int kRewrapDelayMs = 100;

QString quoteForTsv(const QString &text) {
  const bool needsQuotes =
      text.contains(QLatin1Char('\t')) || text.contains(QLatin1Char('\n')) ||
      text.contains(QLatin1Char('\r')) || text.contains(QLatin1Char('"'));
  if (!needsQuotes) {
    return text;
  }
  QString quoted = text;
  quoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
  return QLatin1Char('"') + quoted + QLatin1Char('"');
}

} // namespace

CsvViewer::CsvViewer(QWidget *parent) : QWidget(parent) {
  setupUi();
  applyStyle();
}

bool CsvViewer::isSupportedCsvFormat(const QString &extension) {
  return Csv::isSupportedCsvFormat(extension);
}

void CsvViewer::setupUi() {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  m_bar = new QWidget(this);
  m_bar->setObjectName(QStringLiteral("csvBar"));
  // The viewer can share a split with an editor and its project explorer.
  // Wrap the controls instead of imposing a full toolbar's minimum width.
  auto *barLayout = new FlowLayout(m_bar, 0, 12, 6);
  barLayout->setContentsMargins(10, 6, 10, 6);

  m_headerCheck = new QCheckBox(tr("First row is header"), m_bar);
  m_headerCheck->setToolTip(
      tr("Use the first record as column names instead of data"));
  barLayout->addWidget(m_headerCheck);

  auto *delimiter = new QWidget(m_bar);
  auto *delimiterLayout = new QHBoxLayout(delimiter);
  delimiterLayout->setContentsMargins(0, 0, 0, 0);
  delimiterLayout->setSpacing(6);
  auto *delimiterLabel = new QLabel(tr("Delimiter"), delimiter);
  delimiterLabel->setObjectName(QStringLiteral("csvMuted"));
  delimiterLayout->addWidget(delimiterLabel);
  m_delimiterCombo = new QComboBox(delimiter);
  delimiterLabel->setBuddy(m_delimiterCombo);
  m_delimiterCombo->setObjectName(QStringLiteral("csvDelimiter"));
  m_delimiterCombo->addItem(tr("Auto-detect"), QString());
  m_delimiterCombo->addItem(tr("Comma"), QStringLiteral(","));
  m_delimiterCombo->addItem(tr("Semicolon"), QStringLiteral(";"));
  m_delimiterCombo->addItem(tr("Tab"), QStringLiteral("\t"));
  m_delimiterCombo->addItem(tr("Pipe"), QStringLiteral("|"));
  delimiterLayout->addWidget(m_delimiterCombo);
  barLayout->addWidget(delimiter);

  m_filterEdit = new QLineEdit(m_bar);
  m_filterEdit->setObjectName(QStringLiteral("csvFilter"));
  m_filterEdit->setPlaceholderText(tr("Filter rows (any column)"));
  m_filterEdit->setClearButtonEnabled(true);
  m_filterEdit->setMinimumWidth(200);
  barLayout->addWidget(m_filterEdit);

  m_wrapCheck = new QCheckBox(tr("Wrap text"), m_bar);
  m_wrapCheck->setToolTip(
      tr("Show long cells over several lines (up to %1 rows)")
          .arg(QLocale().toString(kWrapRowLimit)));
  barLayout->addWidget(m_wrapCheck);

  m_detailsCheck = new QCheckBox(tr("Row details"), m_bar);
  m_detailsCheck->setToolTip(tr("Show the selected row in full"));
  barLayout->addWidget(m_detailsCheck);

  m_textButton = new QToolButton(m_bar);
  m_textButton->setObjectName(QStringLiteral("csvTextButton"));
  m_textButton->setText(tr("Edit as text"));
  m_textButton->setToolTip(tr("Open this file in the text editor"));
  barLayout->addWidget(m_textButton);
  layout->addWidget(m_bar);

  m_model = new CsvTableModel(this);
  m_proxy = new CsvProxyModel(this);
  m_proxy->setSourceModel(m_model);

  m_table = new QTableView(this);
  m_table->setObjectName(QStringLiteral("csvTable"));
  m_table->setModel(m_proxy);
  m_table->setSortingEnabled(true);
  m_table->setAlternatingRowColors(true);
  m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
  m_table->setTextElideMode(Qt::ElideRight);
  m_table->setWordWrap(false);
  m_table->setShowGrid(true);
  m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_table->horizontalHeader()->setHighlightSections(false);
  m_table->horizontalHeader()->setSectionsMovable(true);
  m_table->horizontalHeader()->setStretchLastSection(false);
  m_table->horizontalHeader()->setSortIndicatorClearable(true);
  m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft |
                                                   Qt::AlignVCenter);
  m_table->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
  m_table->verticalHeader()->setHighlightSections(false);
  m_table->verticalHeader()->setDefaultSectionSize(kRowHeight);
  m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);

  m_details = new QTextBrowser(this);
  m_details->setObjectName(QStringLiteral("csvDetails"));
  m_details->setOpenLinks(false);
  m_details->setFrameShape(QFrame::NoFrame);

  m_splitter = new QSplitter(Qt::Horizontal, this);
  m_splitter->setChildrenCollapsible(false);
  m_splitter->addWidget(m_table);
  m_splitter->addWidget(m_details);
  m_splitter->setStretchFactor(0, 3);
  m_splitter->setStretchFactor(1, 2);
  layout->addWidget(m_splitter, 1);

  m_footer = new QWidget(this);
  m_footer->setObjectName(QStringLiteral("csvFooter"));
  auto *footerLayout = new QHBoxLayout(m_footer);
  footerLayout->setContentsMargins(10, 4, 10, 4);
  m_infoLabel = new QLabel(m_footer);
  m_infoLabel->setObjectName(QStringLiteral("csvMuted"));
  m_infoLabel->setTextFormat(Qt::PlainText);
  m_infoLabel->setWordWrap(true);
  m_infoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  footerLayout->addWidget(m_infoLabel, 1);
  layout->addWidget(m_footer);

  m_filterTimer = new QTimer(this);
  m_filterTimer->setSingleShot(true);
  m_filterTimer->setInterval(kFilterDelayMs);
  m_rewrapTimer = new QTimer(this);
  m_rewrapTimer->setSingleShot(true);
  m_rewrapTimer->setInterval(kRewrapDelayMs);

  auto *copy = new QShortcut(QKeySequence::Copy, m_table);
  copy->setContext(Qt::WidgetShortcut);
  connect(copy, &QShortcut::activated, this, &CsvViewer::copySelection);

  connect(m_headerCheck, &QCheckBox::toggled, this,
          &CsvViewer::setFirstRowIsHeader);
  connect(m_delimiterCombo, &QComboBox::currentIndexChanged, this, [this]() {
    const QString choice = m_delimiterCombo->currentData().toString();
    setDelimiter(choice.isEmpty() ? QChar() : choice.at(0));
  });
  connect(m_filterEdit, &QLineEdit::textChanged, this,
          [this]() { m_filterTimer->start(); });
  connect(m_filterTimer, &QTimer::timeout, this,
          [this]() { applyFilter(m_filterEdit->text()); });
  connect(m_wrapCheck, &QCheckBox::toggled, this, &CsvViewer::setWrapText);
  connect(m_detailsCheck, &QCheckBox::toggled, this,
          &CsvViewer::setDetailsVisible);
  connect(m_textButton, &QToolButton::clicked, this,
          [this]() { emit editAsTextRequested(m_filePath); });
  connect(m_table->selectionModel(), &QItemSelectionModel::currentRowChanged,
          this, [this]() { updateDetails(); });
  connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this,
          [this]() {
            if (m_wrapEnabled) {
              m_rewrapTimer->start();
            }
          });
  connect(m_rewrapTimer, &QTimer::timeout, this,
          [this]() { refreshRowHeights(true); });
}

void CsvViewer::applyStyle() {
  const QPalette pal = palette();
  const QColor base = pal.color(QPalette::Base);
  const QColor text = pal.color(QPalette::Text);
  const QColor accent = pal.color(QPalette::Highlight);
  const QColor bar = ColorContrast::mix(base, text, 0.07);
  const QColor alt = ColorContrast::mix(base, text, 0.035);
  const QColor border = ColorContrast::mix(base, text, 0.18);
  const QColor grid = ColorContrast::mix(base, text, 0.08);
  const QColor muted =
      ColorContrast::ensure(ColorContrast::mix(text, base, 0.38), bar, 3.0);
  const QColor selectionText =
      ColorContrast::ensure(pal.color(QPalette::HighlightedText), accent);

  const QString css =
      QStringLiteral(
          "QWidget#csvBar { background: %1; border-bottom: 1px solid %2; }"
          "QWidget#csvFooter { background: %1; border-top: 1px solid %2; }"
          "QLabel#csvMuted { color: %3; background: transparent; padding: 0 "
          "4px; "
          "}"
          "QCheckBox { color: %4; spacing: 6px; }"
          "QLineEdit#csvFilter, QComboBox#csvDelimiter { background: %5; "
          "color: %4; border: 1px solid %2; border-radius: 4px; padding: 3px "
          "8px; }"
          "QLineEdit#csvFilter:focus { border-color: %6; }"
          "QToolButton#csvTextButton { background: transparent; color: %4; "
          "border: 1px solid %2; border-radius: 4px; padding: 3px 10px; }"
          "QToolButton#csvTextButton:hover { background: %7; }"
          "QTableView#csvTable { background: %5; alternate-background-color: "
          "%7; color: %4; border: none; gridline-color: %8; outline: none; "
          "selection-background-color: %6; selection-color: %9; }"
          "QTableView#csvTable QTableCornerButton::section { background: %1; "
          "border: none; border-bottom: 1px solid %2; border-right: 1px solid "
          "%2; }"
          "QTableView#csvTable QHeaderView::section { background: %1; color: "
          "%3; border: none; border-right: 1px solid %2; border-bottom: 1px "
          "solid %2; padding: 6px 10px; font-weight: 600; }"
          "QTextBrowser#csvDetails { background: %5; color: %4; border: none; "
          "border-left: 1px solid %2; padding: 8px; }"
          "QSplitter::handle { background: %2; }")
          .arg(bar.name(), border.name(), muted.name(), text.name(),
               base.name(), accent.name(), alt.name(), grid.name(),
               selectionText.name());
  if (css == m_appliedStyle) {
    return;
  }
  m_appliedStyle = css;
  setStyleSheet(css);
}

void CsvViewer::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange ||
      event->type() == QEvent::ApplicationPaletteChange) {
    applyStyle();
    updateDetails();
  }
}

void CsvViewer::showEvent(QShowEvent *event) {
  if (m_refitOnShow) {
    m_refitOnShow = false;
    fitColumns();
  }
  QWidget::showEvent(event);
}

bool CsvViewer::loadFile(const QString &filePath, qint64 maxBytes) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    m_lastError = file.errorString();
    return false;
  }
  readText(file, maxBytes);
  m_lastError.clear();
  m_filePath = filePath;
  m_headerUserSet = false;
  m_delimiterChoice = QChar();
  {
    const QSignalBlocker blocker(m_delimiterCombo);
    m_delimiterCombo->setCurrentIndex(0);
  }
  reload();
  reloadViewerOnChange(this, filePath, [this, maxBytes]() {
    QFile changed(m_filePath);
    if (changed.open(QIODevice::ReadOnly)) {
      readText(changed, maxBytes);
      reload(true);
    }
  });

  bool longText = false;
  const int sample = qMin(m_model->rowCount(), kWidthSampleRows);
  for (int r = 0; r < sample && !longText; ++r) {
    for (int c = 0; c < m_model->columnCount() && !longText; ++c) {
      longText = m_model->cell(r, c).size() > kLongCellChars;
    }
  }
  setDetailsVisible(longText);
  return true;
}

void CsvViewer::readText(QFile &file, qint64 maxBytes) {
  const qint64 fileSize = file.size();
  QByteArray bytes = maxBytes > 0 ? file.read(maxBytes) : file.readAll();
  const bool cut = maxBytes > 0 && fileSize > maxBytes;
  if (cut) {
    // Drop the partial record at the cut, and any split multibyte character.
    const int lastBreak = bytes.lastIndexOf('\n');
    if (lastBreak > 0) {
      bytes.truncate(lastBreak + 1);
    }
  }

  m_fileSize = fileSize;
  m_previewCut = cut;
  m_text = Csv::decode(bytes, &m_utf8);
}

void CsvViewer::reload(bool keepPlace) {
  const QModelIndex current = m_proxy->mapToSource(m_table->currentIndex());
  const int row = current.row();
  const int column = current.column();
  const int top = m_table->verticalScrollBar()->value();
  const int left = m_table->horizontalScrollBar()->value();
  QList<int> widths;
  for (int c = 0; c < m_model->columnCount(); ++c)
    widths << m_table->columnWidth(c);

  m_delimiter = m_delimiterChoice.isNull() ? Csv::detectDelimiter(m_text)
                                           : m_delimiterChoice;
  Csv::Table table = Csv::parse(m_text, m_delimiter, kMaxRows);
  m_rowLimitHit = table.truncated;
  const bool header =
      m_headerUserSet ? m_headerWanted : Csv::looksLikeHeader(table);
  m_model->setTable(std::move(table), header);
  {
    const QSignalBlocker blocker(m_headerCheck);
    m_headerCheck->setChecked(m_model->firstRowIsHeader());
  }
  keepPlace = keepPlace && widths.size() == m_model->columnCount();
  if (keepPlace) {
    for (int c = 0; c < widths.size(); ++c)
      m_table->setColumnWidth(c, widths.at(c));
  } else {
    fitColumns();
  }
  if (m_wrapEnabled && m_model->rowCount() > kWrapRowLimit) {
    setWrapText(false);
  }
  refreshRowHeights();
  const QModelIndex kept =
      keepPlace ? m_proxy->mapFromSource(m_model->index(row, column))
                : QModelIndex();
  if (kept.isValid()) {
    m_table->setCurrentIndex(kept);
  } else if (m_proxy->rowCount() > 0) {
    m_table->setCurrentIndex(m_proxy->index(0, 0));
  }
  if (keepPlace) {
    m_table->verticalScrollBar()->setValue(top);
    m_table->horizontalScrollBar()->setValue(left);
  }
  updateInfo();
  updateDetails();
}

void CsvViewer::fitColumns() {
  const QFontMetrics metrics = m_table->fontMetrics();
  const QFontMetrics headerMetrics = m_table->horizontalHeader()->fontMetrics();
  const int sample = qMin(m_model->rowCount(), kWidthSampleRows);
  for (int c = 0; c < m_model->columnCount(); ++c) {
    int width = headerMetrics.horizontalAdvance(m_model->columnName(c)) + 44;
    for (int r = 0; r < sample; ++r) {
      width = qMax(width, metrics.horizontalAdvance(
                              m_model->cell(r, c).left(kWidthSampleChars)) +
                              kCellPadding);
    }
    m_table->setColumnWidth(c, qBound(kMinColumnWidth, width, kMaxColumnWidth));
  }
}

void CsvViewer::refreshRowHeights(bool keepTopRow) {
  // Row heights change under a pixel scroll offset, which would otherwise show
  // some other part of the file.
  const int topRow = keepTopRow ? m_table->rowAt(0) : -1;
  if (m_wrapEnabled) {
    m_table->resizeRowsToContents();
  } else {
    for (int r = 0; r < m_proxy->rowCount(); ++r) {
      if (m_table->rowHeight(r) != kRowHeight) {
        m_table->setRowHeight(r, kRowHeight);
      }
    }
  }
  if (topRow >= 0) {
    m_table->scrollTo(m_proxy->index(topRow, 0),
                      QAbstractItemView::PositionAtTop);
  }
}

void CsvViewer::applyFilter(const QString &text) {
  m_proxy->setFilterText(text);
  refreshRowHeights();
  // Show the first match, not wherever the old selection happens to be.
  m_table->setCurrentIndex(m_proxy->rowCount() > 0 ? m_proxy->index(0, 0)
                                                   : QModelIndex());
  m_table->scrollToTop();
  updateInfo();
  updateDetails();
}

void CsvViewer::updateInfo() {
  const QLocale locale;
  const int total = m_model->rowCount();
  const int shown = m_proxy->rowCount();
  QStringList parts;
  parts << QFileInfo(m_filePath).fileName();
  parts << (shown == total
                ? tr("%1 rows").arg(locale.toString(total))
                : tr("%1 of %2 rows")
                      .arg(locale.toString(shown), locale.toString(total)));
  parts << tr("%1 columns").arg(m_model->columnCount());
  parts << tr("delimiter: %1").arg(Csv::delimiterName(m_delimiter));
  parts << (m_utf8 ? QStringLiteral("UTF-8") : tr("Latin-1 (not valid UTF-8)"));
  parts << locale.formattedDataSize(m_fileSize);
  if (m_previewCut) {
    parts << tr("preview: the file continues past what is shown");
  }
  if (m_rowLimitHit) {
    parts << tr("first %1 rows only").arg(locale.toString(kMaxRows));
  }
  m_infoLabel->setText(parts.join(QStringLiteral("   |   ")));
}

void CsvViewer::updateDetails() {
  if (!detailsVisible()) {
    return;
  }
  const QPalette pal = palette();
  const QString muted = ColorContrast::mix(pal.color(QPalette::Text),
                                           pal.color(QPalette::Base), 0.38)
                            .name();
  const QModelIndex current = m_table->currentIndex();
  if (!current.isValid()) {
    m_details->setHtml(QStringLiteral("<p style='color:%1'>%2</p>")
                           .arg(muted, tr("Select a row to read it in full.")));
    return;
  }
  const int row = m_proxy->mapToSource(current).row();
  QString html =
      QStringLiteral("<p style='color:%1'>%2</p>")
          .arg(muted, tr("Row %1 of %2")
                          .arg(QLocale().toString(row + 1),
                               QLocale().toString(m_model->rowCount())));
  for (int c = 0; c < m_model->columnCount(); ++c) {
    QString value =
        m_model->cell(row, c).left(kDetailsMaxChars).toHtmlEscaped();
    value.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    html +=
        QStringLiteral("<p style='margin:0 0 14px 0'><span style='color:%1; "
                       "font-weight:600'>%2</span><br>%3</p>")
            .arg(muted, m_model->columnName(c).toHtmlEscaped(), value);
  }
  m_details->setHtml(html);
}

int CsvViewer::dataRowCount() const { return m_model->rowCount(); }
int CsvViewer::visibleRowCount() const { return m_proxy->rowCount(); }
int CsvViewer::columnCount() const { return m_model->columnCount(); }
bool CsvViewer::firstRowIsHeader() const { return m_model->firstRowIsHeader(); }
bool CsvViewer::detailsVisible() const { return !m_details->isHidden(); }

QString CsvViewer::columnName(int column) const {
  return m_model->columnName(column);
}

QString CsvViewer::cellText(int visibleRow, int column) const {
  const QModelIndex source =
      m_proxy->mapToSource(m_proxy->index(visibleRow, column));
  return source.isValid() ? m_model->cell(source.row(), source.column())
                          : QString();
}

void CsvViewer::setFilterText(const QString &text) {
  m_filterTimer->stop();
  if (m_filterEdit->text() != text) {
    const QSignalBlocker blocker(m_filterEdit);
    m_filterEdit->setText(text);
  }
  applyFilter(text);
}

void CsvViewer::setFirstRowIsHeader(bool firstRowIsHeader) {
  m_headerUserSet = true;
  m_headerWanted = firstRowIsHeader;
  m_model->setFirstRowIsHeader(firstRowIsHeader);
  {
    const QSignalBlocker blocker(m_headerCheck);
    m_headerCheck->setChecked(m_model->firstRowIsHeader());
  }
  fitColumns();
  refreshRowHeights();
  if (m_proxy->rowCount() > 0) {
    m_table->setCurrentIndex(m_proxy->index(0, 0));
  }
  updateInfo();
  updateDetails();
}

void CsvViewer::setDelimiter(QChar delimiter) {
  m_delimiterChoice = delimiter;
  {
    const QSignalBlocker blocker(m_delimiterCombo);
    const int index = m_delimiterCombo->findData(
        delimiter.isNull() ? QString() : QString(delimiter));
    m_delimiterCombo->setCurrentIndex(index < 0 ? 0 : index);
  }
  reload();
}

void CsvViewer::setWrapText(bool wrap) {
  const bool allowed = wrap && m_model->rowCount() <= kWrapRowLimit;
  m_wrapEnabled = allowed;
  {
    const QSignalBlocker blocker(m_wrapCheck);
    m_wrapCheck->setChecked(allowed);
  }
  m_table->setWordWrap(allowed);
  m_table->setTextElideMode(allowed ? Qt::ElideNone : Qt::ElideRight);
  refreshRowHeights(true);
}

void CsvViewer::setDetailsVisible(bool visible) {
  {
    const QSignalBlocker blocker(m_detailsCheck);
    m_detailsCheck->setChecked(visible);
  }
  m_details->setVisible(visible);
  updateDetails();
}

QString CsvViewer::selectionText() const {
  const QModelIndexList selected = m_table->selectionModel()->selectedIndexes();
  if (selected.isEmpty()) {
    return QString();
  }
  QMap<int, QMap<int, QString>> grid;
  int firstColumn = selected.first().column();
  int lastColumn = firstColumn;
  for (const QModelIndex &index : selected) {
    grid[index.row()][index.column()] =
        index.data(CsvTableModel::FullTextRole).toString();
    firstColumn = qMin(firstColumn, index.column());
    lastColumn = qMax(lastColumn, index.column());
  }
  QStringList lines;
  for (auto row = grid.constBegin(); row != grid.constEnd(); ++row) {
    QStringList cells;
    for (int c = firstColumn; c <= lastColumn; ++c) {
      cells << quoteForTsv(row.value().value(c));
    }
    lines << cells.join(QLatin1Char('\t'));
  }
  return lines.join(QLatin1Char('\n'));
}

void CsvViewer::copySelection() {
  const QString text = selectionText();
  if (!text.isEmpty()) {
    QGuiApplication::clipboard()->setText(text);
  }
}
