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
    return int((columnIsNumeric(index.column()) ? Qt::AlignRight
                                                : Qt::AlignLeft) |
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

CsvProxyModel::CsvProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent) {}

void CsvProxyModel::setFilterText(const QString &text) {
  if (text == m_filterText) {
    return;
  }
  m_filterText = text;
  invalidateFilter();
}

bool CsvProxyModel::filterAcceptsRow(int sourceRow,
                                     const QModelIndex &) const {
  if (m_filterText.isEmpty()) {
    return true;
  }
  const auto *model = qobject_cast<const CsvTableModel *>(sourceModel());
  if (!model) {
    return true;
  }
  for (int c = 0; c < model->columnCount(); ++c) {
    if (model->cell(sourceRow, c).contains(m_filterText,
                                           Qt::CaseInsensitive)) {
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
    bool aOk = false;
    bool bOk = false;
    const double x = a.toDouble(&aOk);
    const double y = b.toDouble(&bOk);
    // Blank cells sort before numbers.
    if (aOk && bOk) {
      return x < y;
    }
    return !aOk && bOk;
  }
  return QString::compare(a, b, Qt::CaseInsensitive) < 0;
}
