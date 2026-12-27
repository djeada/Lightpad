#include "csvmodel.h"

#include <QtGlobal>

namespace {

constexpr int kNumericSampleRows = 5000;
constexpr int kDisplayMaxChars = 400;

QString singleLine(const QString &text) {
  QString out = text.left(kDisplayMaxChars);
  out.replace(QStringLiteral("\r\n"), QStringLiteral("↵"));
  out.replace(QLatin1Char('\n'), QStringLiteral("↵"));
  out.replace(QLatin1Char('\r'), QStringLiteral("↵"));
  if (text.size() > kDisplayMaxChars) {
    out += QStringLiteral("…");
  }
  return out;
}

} // namespace

CsvTableModel::CsvTableModel(QObject *parent) : QAbstractTableModel(parent) {}

void CsvTableModel::setTable(Csv::Table table, bool firstRowIsHeader) {
  beginResetModel();
  m_table = std::move(table);
  m_firstRowIsHeader = firstRowIsHeader && m_table.rows.size() > 0;
  classifyColumns();
  endResetModel();
}

void CsvTableModel::setFirstRowIsHeader(bool firstRowIsHeader) {
  const bool wanted = firstRowIsHeader && m_table.rows.size() > 0;
  if (wanted == m_firstRowIsHeader) {
    return;
  }
  beginResetModel();
  m_firstRowIsHeader = wanted;
  classifyColumns();
  endResetModel();
}

void CsvTableModel::classifyColumns() {
  QVector<bool> sawNumber(m_table.columnCount, false);
  QVector<bool> sawText(m_table.columnCount, false);
  const int first = firstDataRecord();
  const int last = qMin(int(m_table.rows.size()), first + kNumericSampleRows);
  for (int r = first; r < last; ++r) {
    const QStringList &record = m_table.rows.at(r);
    for (int c = 0; c < record.size(); ++c) {
      const QString &text = record.at(c);
      if (text.trimmed().isEmpty()) {
        continue;
      }
      if (Csv::isNumeric(text)) {
        sawNumber[c] = true;
      } else {
        sawText[c] = true;
      }
    }
  }
  m_numericColumns.resize(m_table.columnCount);
  for (int c = 0; c < m_table.columnCount; ++c) {
    m_numericColumns[c] = sawNumber[c] && !sawText[c];
  }
}

QString CsvTableModel::cell(int row, int column) const {
  const int record = row + firstDataRecord();
  if (row < 0 || column < 0 || record >= m_table.rows.size()) {
    return QString();
  }
  const QStringList &fields = m_table.rows.at(record);
  return column < fields.size() ? fields.at(column) : QString();
}

QString CsvTableModel::columnName(int column) const {
  if (m_firstRowIsHeader && !m_table.rows.isEmpty()) {
    const QStringList &header = m_table.rows.first();
    if (column >= 0 && column < header.size() &&
        !header.at(column).trimmed().isEmpty()) {
      return header.at(column);
    }
  }
  return tr("Column %1").arg(column + 1);
}

bool CsvTableModel::columnIsNumeric(int column) const {
  return column >= 0 && column < m_numericColumns.size() &&
         m_numericColumns.at(column);
}

int CsvTableModel::rowCount(const QModelIndex &parent) const {
  if (parent.isValid()) {
    return 0;
  }
  return qMax(0, int(m_table.rows.size()) - firstDataRecord());
}

int CsvTableModel::columnCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : m_table.columnCount;
}

QVariant CsvTableModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid()) {
    return QVariant();
  }
  switch (role) {
  case Qt::DisplayRole:
    return singleLine(cell(index.row(), index.column()));
  case FullTextRole:
    return cell(index.row(), index.column());
  case Qt::TextAlignmentRole:
    return int(
        (columnIsNumeric(index.column()) ? Qt::AlignRight : Qt::AlignLeft) |
        Qt::AlignVCenter);
  default:
    return QVariant();
  }
}

QVariant CsvTableModel::headerData(int section, Qt::Orientation orientation,
                                   int role) const {
  if (role == Qt::DisplayRole) {
    return orientation == Qt::Horizontal ? QVariant(columnName(section))
                                         : QVariant(section + 1);
  }
  if (role == Qt::TextAlignmentRole && orientation == Qt::Vertical) {
    return int(Qt::AlignRight | Qt::AlignVCenter);
  }
  return QVariant();
}

CsvProxyModel::CsvProxyModel(QObject *parent) : QSortFilterProxyModel(parent) {}

void CsvProxyModel::setFilterText(const QString &text) {
  CsvFilter filter;
  filter.text = text;
  setFilter(filter);
}

void CsvProxyModel::setFilter(const CsvFilter &filter) {
  if (m_filter.text == filter.text && m_filter.column == filter.column &&
      m_filter.mode == filter.mode &&
      m_filter.sensitivity == filter.sensitivity) {
    return;
  }
  m_filter = filter;
  if (filter.isNumeric()) {
    m_threshold = Csv::number(filter.text);
  }
  invalidateFilter();
}

bool CsvProxyModel::filterValid() const {
  return !m_filter.isNumeric() || m_filter.text.isEmpty() ||
         m_threshold.isValid();
}

bool CsvProxyModel::matches(const QString &value) const {
  using Mode = CsvFilter::Mode;
  const auto &text = m_filter.text;
  const auto cs = m_filter.sensitivity;
  switch (m_filter.mode) {
  case Mode::Contains:
    return value.contains(text, cs);
  case Mode::Equals:
    return value.compare(text, cs) == 0;
  case Mode::StartsWith:
    return value.startsWith(text, cs);
  case Mode::EndsWith:
    return value.endsWith(text, cs);
  case Mode::Empty:
    return value.isEmpty();
  case Mode::NotEmpty:
    return !value.isEmpty();
  default:
    break;
  }

  const auto number = Csv::number(value);
  if (!number.isValid()) {
    return false;
  }
  switch (m_filter.mode) {
  case Mode::Less:
    return number < m_threshold;
  case Mode::AtMost:
    return !(m_threshold < number);
  case Mode::Greater:
    return m_threshold < number;
  case Mode::AtLeast:
    return !(number < m_threshold);
  default:
    return false;
  }
}

bool CsvProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &) const {
  if (m_filter.needsText() && m_filter.text.isEmpty()) {
    return true;
  }
  if (!filterValid()) {
    return false;
  }
  const auto *model = qobject_cast<const CsvTableModel *>(sourceModel());
  if (!model) {
    return true;
  }
  if (m_filter.column >= 0) {
    return m_filter.column < model->columnCount() &&
           matches(model->cell(sourceRow, m_filter.column));
  }
  for (int c = 0; c < model->columnCount(); ++c) {
    if (matches(model->cell(sourceRow, c))) {
      return true;
    }
  }
  return false;
}

bool CsvProxyModel::lessThan(const QModelIndex &left,
                             const QModelIndex &right) const {
  const auto *model = qobject_cast<const CsvTableModel *>(sourceModel());
  if (!model) {
    return QSortFilterProxyModel::lessThan(left, right);
  }
  const QString a = model->cell(left.row(), left.column());
  const QString b = model->cell(right.row(), right.column());
  if (model->columnIsNumeric(left.column())) {
    return Csv::number(a) < Csv::number(b);
  }
  return QString::compare(a, b, Qt::CaseInsensitive) < 0;
}
