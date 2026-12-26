#include "csvdocument.h"

#include <QMap>
#include <QSet>
#include <QStringDecoder>

#include <tuple>

namespace Csv {

namespace {

constexpr int kDelimiterSampleChars = 64 * 1024;
constexpr int kDelimiterSampleRows = 20;
constexpr int kHeaderSampleRows = 50;
constexpr int kHeaderLabelMaxChars = 64;

bool hasMoreContent(const QString &text, int from, QChar delimiter) {
  for (int i = from; i < text.size(); ++i) {
    if (text.at(i) == delimiter || !text.at(i).isSpace()) {
      return true;
    }
  }
  return false;
}

} // namespace

bool isSupportedCsvFormat(const QString &extension) {
  const QString ext = extension.toLower();
  return ext == QLatin1String("csv") || ext == QLatin1String("tsv");
}

QString decode(const QByteArray &bytes, bool *wasUtf8, bool previewCut) {
  QByteArray data = bytes;
  if (data.startsWith("\xEF\xBB\xBF")) {
    data.remove(0, 3);
  }
  // A stateful decoder buffers an incomplete suffix for the next chunk.
  // At real EOF the same bytes must still trigger the Latin-1 fallback.
  const auto flags = previewCut ? QStringConverter::Flag::Default
                                : QStringConverter::Flag::Stateless;
  QStringDecoder decoder(QStringConverter::Utf8, flags);
  const QString text = decoder.decode(data);
  const bool valid = !decoder.hasError();
  if (wasUtf8) {
    *wasUtf8 = valid;
  }
  return valid ? text : QString::fromLatin1(data);
}

Table parse(const QString &text, QChar delimiter, int maxRows,
            bool completeRecordsOnly) {
  Table table;
  table.delimiter = delimiter;
  if (delimiter == QLatin1Char('"') || delimiter == QLatin1Char('\n') ||
      delimiter == QLatin1Char('\r')) {
    return table;
  }

  QStringList record;
  QString field;
  bool inQuotes = false;
  bool atFieldStart = true;
  bool sawContent = false;

  const auto finishRecord = [&]() {
    if (sawContent) {
      record.append(field);
      table.columnCount = qMax(table.columnCount, int(record.size()));
      table.rows.append(record);
    }
    record.clear();
    field.clear();
    inQuotes = false;
    atFieldStart = true;
    sawContent = false;
  };

  const int size = text.size();
  for (int i = 0; i < size; ++i) {
    const QChar c = text.at(i);

    if (inQuotes) {
      if (c == QLatin1Char('"')) {
        if (i + 1 < size && text.at(i + 1) == QLatin1Char('"')) {
          field += QLatin1Char('"');
          ++i;
        } else {
          inQuotes = false;
        }
      } else {
        field += c;
      }
      continue;
    }

    if (c == QLatin1Char('"') && atFieldStart) {
      inQuotes = true;
      atFieldStart = false;
      sawContent = true;
      continue;
    }
    if (c == delimiter) {
      record.append(field);
      field.clear();
      atFieldStart = true;
      sawContent = true;
      continue;
    }
    if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
      if (c == QLatin1Char('\r') && i + 1 < size &&
          text.at(i + 1) == QLatin1Char('\n')) {
        ++i;
      }
      finishRecord();
      if (maxRows > 0 && table.rows.size() >= maxRows) {
        table.truncated = hasMoreContent(text, i + 1, delimiter);
        return table;
      }
      continue;
    }

    field += c;
    atFieldStart = false;
    sawContent = true;
  }
  // Only real EOF can terminate a record without a line break. A preview
  // may even end on a line break inside a quoted field.
  if (!completeRecordsOnly) {
    finishRecord();
  }
  return table;
}

QChar detectDelimiter(const QString &text, bool completeRecordsOnly) {
  static const QChar candidates[] = {QLatin1Char(','), QLatin1Char(';'),
                                     QLatin1Char('\t'), QLatin1Char('|')};
  const QString sample = text.left(kDelimiterSampleChars);

  QChar best = QLatin1Char(',');
  std::tuple<bool, int, int> bestScore{};
  for (const QChar candidate : candidates) {
    const Table table = parse(sample, candidate, kDelimiterSampleRows,
                              completeRecordsOnly);
    QMap<int, int> widths;
    for (const QStringList &row : table.rows) {
      ++widths[row.size()];
    }
    int modeWidth = 0;
    int modeCount = 0;
    for (auto it = widths.constBegin(); it != widths.constEnd(); ++it) {
      if (it.value() > modeCount ||
          (it.value() == modeCount && it.key() > modeWidth)) {
        modeWidth = it.key();
        modeCount = it.value();
      }
    }
    if (modeWidth < 2) {
      continue;
    }
    // A cut quoted field can look like many regular rows with the wrong
    // delimiter. Prefer a preview that also explains the first record.
    const bool fitsFirst =
        completeRecordsOnly && table.rows.first().size() == modeWidth;
    const auto score = std::make_tuple(fitsFirst, modeCount, modeWidth);
    if (score > bestScore) {
      bestScore = score;
      best = candidate;
    }
  }
  return best;
}

Number number(QStringView text) {
  const auto trimmed = text.trimmed();
  return Number(std::u16string_view(trimmed.utf16(),
                                    static_cast<std::size_t>(trimmed.size())));
}

bool isNumeric(const QString &text) { return number(text).isValid(); }

bool looksLikeHeader(const Table &table) {
  if (table.rows.size() < 2) {
    return false;
  }
  const QStringList &first = table.rows.first();
  const int sampleEnd = qMin(int(table.rows.size()), kHeaderSampleRows + 1);

  // A column of numbers under a non-numeric first cell reads as a header.
  for (int column = 0; column < first.size(); ++column) {
    const QString &label = first.at(column);
    if (label.trimmed().isEmpty() || isNumeric(label)) {
      continue;
    }
    bool sawNumber = false;
    bool allNumbers = true;
    for (int r = 1; r < sampleEnd && allNumbers; ++r) {
      const QStringList &row = table.rows.at(r);
      if (column >= row.size()) {
        continue;
      }
      if (isNumeric(row.at(column))) {
        sawNumber = true;
      } else {
        allNumbers = false;
      }
    }
    if (sawNumber && allNumbers) {
      return true;
    }
  }

  // An all-text table: distinct, short, non-numeric labels in the first row.
  if (first.size() < 2) {
    return false;
  }
  QSet<QString> seen;
  for (const QString &label : first) {
    const QString trimmed = label.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > kHeaderLabelMaxChars ||
        isNumeric(trimmed) || seen.contains(trimmed)) {
      return false;
    }
    seen.insert(trimmed);
  }
  return true;
}

QString delimiterName(QChar delimiter) {
  if (delimiter == QLatin1Char(',')) {
    return QStringLiteral("comma");
  }
  if (delimiter == QLatin1Char(';')) {
    return QStringLiteral("semicolon");
  }
  if (delimiter == QLatin1Char('\t')) {
    return QStringLiteral("tab");
  }
  if (delimiter == QLatin1Char('|')) {
    return QStringLiteral("pipe");
  }
  return QString(delimiter);
}

} // namespace Csv
