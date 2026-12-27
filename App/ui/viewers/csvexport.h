#ifndef CSVEXPORT_H
#define CSVEXPORT_H

#include <QStringList>
#include <QVector>
#include <functional>

class CsvProxyModel;
class QHeaderView;
class QTableView;

namespace Csv {

QString selectionText(const QTableView &table, bool includeHeaders);

// Capture the current view before opening the save dialog. If the source is
// replaced while the dialog is up, the row indices still refer to these records.
class ViewExport {
public:
  ViewExport(const CsvProxyModel &proxy, const QHeaderView &header,
             const QString &source);

  int recordCount() const { return int(m_rows.size()); }

  // Return false with an empty error on cancellation. The progress callback
  // receives the number of records written and returns false to cancel.
  bool save(const QString &path, QChar delimiter, QString &error,
            const std::function<bool(int)> &progress = {}) const;

private:
  QString m_source;
  QVector<QStringList> m_records;
  QVector<int> m_rows;
  QVector<int> m_columns;
};

} // namespace Csv

#endif
