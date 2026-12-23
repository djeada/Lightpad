#ifndef CSVVIEWER_H
#define CSVVIEWER_H

#include "csvdocument.h"
#include "csvmodel.h"

#include <QString>
#include <QWidget>

class QFile;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSplitter;
class QTableView;
class QTextBrowser;
class QTimer;
class QToolButton;

// Read-only table view of a CSV or TSV file: sortable columns, a row filter, a
// details pane that shows one row in full, header and delimiter detection.
class CsvViewer : public QWidget {
  Q_OBJECT

public:
  explicit CsvViewer(QWidget *parent = nullptr);

  // `maxBytes` > 0 reads only the start of the file, up to its last full line.
  bool loadFile(const QString &filePath, qint64 maxBytes = 0);
  QString lastError() const { return m_lastError; }
  QString getFilePath() const { return m_filePath; }

  static bool isSupportedCsvFormat(const QString &extension);

  int dataRowCount() const;
  int visibleRowCount() const;
  int columnCount() const;
  bool firstRowIsHeader() const;
  QChar delimiter() const { return m_delimiter; }
  bool isTruncated() const { return m_previewCut || m_rowLimitHit; }
  QString columnName(int column) const;
  QString cellText(int visibleRow, int column) const;
  QString selectionText() const;
  bool wrapText() const { return m_wrapEnabled; }
  bool detailsVisible() const;

public slots:
  void setFilterText(const QString &text);
  void setFirstRowIsHeader(bool firstRowIsHeader);
  // A null QChar means auto-detect.
  void setDelimiter(QChar delimiter);
  void setWrapText(bool wrap);
  void setDetailsVisible(bool visible);
  void copySelection();

signals:
  void editAsTextRequested(const QString &filePath);

protected:
  void changeEvent(QEvent *event) override;
  void showEvent(QShowEvent *event) override;

private:
  void setupUi();
  void applyStyle();
  void reload(bool keepPlace = false);
  void readText(QFile &file, qint64 maxBytes);
  void fitColumns();
  // Widths measured before the first show used the wrong font.
  bool m_refitOnShow = true;
  void applyFilter(const QString &text);
  // Re-measures rows; `keepTopRow` keeps the row now at the top in place.
  void refreshRowHeights(bool keepTopRow = false);
  void updateInfo();
  void updateDetails();

  QWidget *m_bar = nullptr;
  QCheckBox *m_headerCheck = nullptr;
  QComboBox *m_delimiterCombo = nullptr;
  QLineEdit *m_filterEdit = nullptr;
  QCheckBox *m_wrapCheck = nullptr;
  QCheckBox *m_detailsCheck = nullptr;
  QToolButton *m_textButton = nullptr;
  QSplitter *m_splitter = nullptr;
  QTableView *m_table = nullptr;
  QTextBrowser *m_details = nullptr;
  QWidget *m_footer = nullptr;
  QLabel *m_infoLabel = nullptr;
  QTimer *m_filterTimer = nullptr;
  QTimer *m_rewrapTimer = nullptr;

  CsvTableModel *m_model = nullptr;
  CsvProxyModel *m_proxy = nullptr;

  QString m_filePath;
  QString m_lastError;
  QString m_text;
  QString m_appliedStyle;
  qint64 m_fileSize = 0;
  QChar m_delimiter = QLatin1Char(',');
  QChar m_delimiterChoice;
  bool m_utf8 = true;
  bool m_headerUserSet = false;
  bool m_headerWanted = false;
  bool m_previewCut = false;
  bool m_rowLimitHit = false;
  bool m_wrapEnabled = false;
};

#endif
