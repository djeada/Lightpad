#include "csvexport.h"
#include "csvmodel.h"

#include <QBitArray>
#include <QFileInfo>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QSaveFile>
#include <QTableView>

namespace Csv {

namespace {

QString quoteField(QString text, QChar delimiter) {
  if (!text.contains(delimiter) && !text.contains('"') &&
      !text.contains('\r') && !text.contains('\n')) {
    return text;
  }
  text.replace('"', QStringLiteral("\"\""));
  return QLatin1Char('"') + text + QLatin1Char('"');
}

} // namespace

QString selectionText(const QTableView &table, bool includeHeaders) {
  const auto *selection = table.selectionModel();
  const auto *model = table.model();
  if (!selection || !selection->hasSelection()) {
    return {};
  }
  // Work with ranges instead of making a QModelIndex and a map entry for
  // every cell of a Select All. Keep gaps within a row as empty TSV fields.
  const auto *header = table.horizontalHeader();
  int first = header->count();
  int last = -1;
  QBitArray rows(model->rowCount());
  const auto ranges = selection->selection();
  for (const auto &range : ranges) {
    rows.fill(true, range.top(), range.bottom() + 1);
    for (int c = range.left(); c <= range.right(); ++c) {
      const int visual = header->visualIndex(c);
      first = qMin(first, visual);
      last = qMax(last, visual);
    }
  }

  QString result;
  bool haveLine = false;
  for (int r = includeHeaders ? -1 : 0; r < rows.size(); ++r) {
    if (r >= 0 && !rows.testBit(r)) {
      continue;
    }
    if (haveLine) {
      result += '\n';
    }
    haveLine = true;
    for (int visual = first; visual <= last; ++visual) {
      const int c = header->logicalIndex(visual);
      if (visual > first) {
        result += '\t';
      }
      if (r < 0) {
        result += quoteField(model->headerData(c, Qt::Horizontal).toString(),
                             '\t');
      } else {
        const QModelIndex index = model->index(r, c);
        if (selection->isSelected(index)) {
          result += quoteField(index.data(CsvTableModel::FullTextRole).toString(),
                               '\t');
        }
      }
    }
  }
  return result;
}

ViewExport::ViewExport(const CsvProxyModel &proxy, const QHeaderView &header,
                       const QString &source)
    : m_source(source) {
  const auto *model = qobject_cast<const CsvTableModel *>(proxy.sourceModel());
  if (!model || !proxy.columnCount() || !proxy.rowCount()) {
    return;
  }
  // Qt implicitly shares the original strings. Only the ordering needs a
  // separate allocation, even for a million-row file.
  m_records = model->table().rows;
  const int offset = model->firstRowIsHeader() ? 1 : 0;
  m_rows.reserve(proxy.rowCount() + offset);
  if (offset) {
    m_rows.append(0);
  }
  for (int r = 0; r < proxy.rowCount(); ++r) {
    m_rows.append(proxy.mapToSource(proxy.index(r, 0)).row() + offset);
  }
  for (int c = 0; c < header.count(); ++c) {
    m_columns.append(header.logicalIndex(c));
  }
}

bool ViewExport::save(const QString &path, QChar delimiter, QString &error,
                      const std::function<bool(int)> &progress) const {
  error.clear();
  if (m_rows.isEmpty() || m_columns.isEmpty()) {
    error = QObject::tr("There are no matching rows to export.");
    return false;
  }
  const QFileInfo target(path);
  const QFileInfo source(m_source);
  if (target.absoluteFilePath() == source.absoluteFilePath() ||
      (source.exists() && target == source)) {
    error = QObject::tr("Choose a different file to keep the original intact.");
    return false;
  }

  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    error = file.errorString();
    return false;
  }
  int written = 0;
  for (int row : m_rows) {
    const auto &record = m_records.at(row);
    QString line;
    for (int i = 0; i < m_columns.size(); ++i) {
      if (i) {
        line += delimiter;
      }
      line += quoteField(record.value(m_columns.at(i)), delimiter);
    }
    if (line.isEmpty()) {
      // A single empty field must survive a parser that skips blank lines.
      line = QStringLiteral("\"\"");
    }
    line += '\n';
    const QByteArray bytes = line.toUtf8();
    if (file.write(bytes) != bytes.size()) {
      error = file.errorString();
      file.cancelWriting();
      return false;
    }
    ++written;
    if (progress && (written % 256 == 0 || written == recordCount()) &&
        !progress(written)) {
      file.cancelWriting();
      return false;
    }
  }
  if (!file.commit()) {
    error = file.errorString();
    return false;
  }
  return true;
}

} // namespace Csv
