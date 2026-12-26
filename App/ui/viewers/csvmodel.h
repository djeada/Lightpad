#ifndef CSVMODEL_H
#define CSVMODEL_H

#include "csvdocument.h"

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QVector>

// Read-only table over a parsed CSV. Rows are numbered from the first data row
// when the first record is a header.
class CsvTableModel : public QAbstractTableModel {
  Q_OBJECT

public:
  enum Role { FullTextRole = Qt::UserRole + 1 };

  explicit CsvTableModel(QObject *parent = nullptr);

  void setTable(Csv::Table table, bool firstRowIsHeader);
  void setFirstRowIsHeader(bool firstRowIsHeader);
  bool firstRowIsHeader() const { return m_firstRowIsHeader; }
  const Csv::Table &table() const { return m_table; }

  // Full, unmodified text of a data cell; empty outside the table.
  QString cell(int row, int column) const;
  QString columnName(int column) const;
  bool columnIsNumeric(int column) const;

  int rowCount(const QModelIndex &parent = QModelIndex()) const override;
  int columnCount(const QModelIndex &parent = QModelIndex()) const override;
  QVariant data(const QModelIndex &index,
                int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation,
                      int role = Qt::DisplayRole) const override;

private:
  void classifyColumns();
  int firstDataRecord() const { return m_firstRowIsHeader ? 1 : 0; }

  Csv::Table m_table;
  bool m_firstRowIsHeader = false;
  QVector<bool> m_numericColumns;
};

// The column is a source model index, independent of the order of the headers.
struct CsvFilter {
  enum class Mode {
    Contains, Equals, StartsWith, EndsWith, Empty, NotEmpty,
    Less, AtMost, Greater, AtLeast
  };

  QString text;
  int column = -1; // Any column
  Mode mode = Mode::Contains;
  Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;

  bool needsText() const { return mode != Mode::Empty && mode != Mode::NotEmpty; }
  bool isNumeric() const {
    return mode == Mode::Less || mode == Mode::AtMost ||
           mode == Mode::Greater || mode == Mode::AtLeast;
  }
};

class CsvProxyModel : public QSortFilterProxyModel {
  Q_OBJECT

public:
  explicit CsvProxyModel(QObject *parent = nullptr);

  void setFilterText(const QString &text);
  QString filterText() const { return m_filter.text; }
  void setFilter(const CsvFilter &filter);
  bool filterValid() const;

protected:
  bool filterAcceptsRow(int sourceRow,
                        const QModelIndex &sourceParent) const override;
  bool lessThan(const QModelIndex &left,
                const QModelIndex &right) const override;

private:
  bool matches(const QString &value) const;
  CsvFilter m_filter;
  Csv::Number m_threshold{u""};
};

#endif
