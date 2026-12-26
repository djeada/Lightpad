#ifndef CSVDOCUMENT_H
#define CSVDOCUMENT_H

#include "csvnumber.h"

#include <QByteArray>
#include <QChar>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

// Parsing and sniffing for delimited text. No widgets: everything here can be
// tested without a QApplication.
namespace Csv {

struct Table {
  // Every record in file order. The header, when there is one, is rows[0].
  QVector<QStringList> rows;
  // Width of the widest record; shorter records are padded when displayed.
  int columnCount = 0;
  QChar delimiter = QLatin1Char(',');
  // True when parsing stopped at the row limit and more records follow.
  bool truncated = false;
};

bool isSupportedCsvFormat(const QString &extension);

// Strips a UTF-8 byte order mark and decodes as UTF-8, falling back to Latin-1
// when the bytes are not valid UTF-8. `wasUtf8` reports which one was used.
// For a byte-limited preview, leave a split UTF-8 character out of the result.
QString decode(const QByteArray &bytes, bool *wasUtf8 = nullptr,
               bool previewCut = false);

// Picks comma, semicolon, tab or pipe: the one that splits the first rows into
// the most consistent number of columns. Comma when nothing splits.
QChar detectDelimiter(const QString &text, bool completeRecordsOnly = false);

// RFC 4180 with the usual leniencies: quoted fields may hold delimiters,
// line breaks and doubled quotes; CRLF, LF and CR all end a record; blank
// lines are skipped; an unterminated quote runs to the end of the input.
// `maxRows` of 0 means no limit. In a byte-limited preview, set
// `completeRecordsOnly` to require a record terminator outside quotes.
Table parse(const QString &text, QChar delimiter, int maxRows = 0,
            bool completeRecordsOnly = false);

// Parse a decimal after trimming surrounding whitespace.
Number number(QStringView text);
// True for numbers such as 12, -3.5, .5 and 1e6 (exponents up to ±1,000,000).
bool isNumeric(const QString &text);

// Heuristic for "is the first record column names?": a column that is numeric
// in the data but not in the first row, or an all-text table whose first row is
// made of distinct short labels. The viewer lets the user override it.
bool looksLikeHeader(const Table &table);

QString delimiterName(QChar delimiter);

} // namespace Csv

#endif
