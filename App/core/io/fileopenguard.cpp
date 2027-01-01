#include "fileopenguard.h"

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>
#include <QStringDecoder>
#include <QStringEncoder>

namespace FileOpenGuard {

bool looksBinary(const QByteArray &sample) { return sample.contains('\0'); }

QString formatSize(qint64 bytes) {
  constexpr double kb = 1024.0;
  constexpr double mb = kb * 1024.0;
  constexpr double gb = mb * 1024.0;

  if (bytes >= static_cast<qint64>(gb)) {
    return QObject::tr("%1 GB").arg(bytes / gb, 0, 'f', 1);
  }
  if (bytes >= static_cast<qint64>(mb)) {
    return QObject::tr("%1 MB").arg(bytes / mb, 0, 'f', 1);
  }
  if (bytes >= static_cast<qint64>(kb)) {
    return QObject::tr("%1 KB").arg(bytes / kb, 0, 'f', 1);
  }
  return QObject::tr("%n byte(s)", "", static_cast<int>(bytes));
}

Assessment assess(const QString &filePath, qint64 largeThreshold) {
  Assessment result;

  const QFileInfo info(filePath);
  if (!info.exists() || !info.isFile()) {
    result.verdict = Verdict::Unreadable;
    result.summary = QObject::tr("There is no file at %1.").arg(filePath);
    return result;
  }

  result.exists = true;
  result.sizeBytes = info.size();

  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    result.verdict = Verdict::Unreadable;
    result.summary = QObject::tr("%1 cannot be read.").arg(info.fileName());
    return result;
  }

  const QByteArray sample = file.read(BinarySampleBytes);
  if (file.error() != QFileDevice::NoError) {
    result.verdict = Verdict::Unreadable;
    result.summary = QObject::tr("%1 cannot be read.").arg(info.fileName());
    return result;
  }

  result.looksBinary = looksBinary(sample);

  if (result.looksBinary) {
    result.verdict = Verdict::Binary;
    result.summary = QObject::tr("%1 is not a text file (%2).")
                         .arg(info.fileName(), formatSize(result.sizeBytes));
    result.consequence = QObject::tr(
        "Opening it in the editor shows unreadable characters, and saving "
        "afterwards would corrupt it. It can be opened read-only if you want "
        "to look at it.");
    return result;
  }

  if (result.sizeBytes >= largeThreshold) {
    result.verdict = Verdict::Large;
    result.summary = QObject::tr("%1 is %2, which is large for the editor.")
                         .arg(info.fileName(), formatSize(result.sizeBytes));
    result.consequence =
        QObject::tr("Loading it whole needs several times its size in memory "
                    "and can stop Lightpad responding. Opening the first %1 "
                    "read-only is usually enough to see what is in it.")
            .arg(formatSize(PreviewBytes));
    return result;
  }

  result.verdict = Verdict::Open;
  return result;
}

QString decodeText(const QByteArray &bytes, TextFormat *format,
                   bool truncated) {
  static const QByteArray utf8Bom("\xEF\xBB\xBF");

  TextFormat detected;
  // QStringDecoder consumes one leading BOM. A second U+FEFF is text.
  QStringDecoder decoder(QStringDecoder::Utf8,
                         truncated ? QStringConverter::Flag::Default
                                   : QStringConverter::Flag::Stateless);
  QString text = decoder.decode(bytes);

  if (decoder.hasError()) {
    text = QString::fromLatin1(bytes);
    detected.encoding = TextEncoding::Latin1;
    detected.hasBom = false;
  } else {
    detected.encoding = TextEncoding::Utf8;
    detected.hasBom = bytes.startsWith(utf8Bom);
  }

  // Both encodings represent CR and LF as single bytes. Most source files
  // need no normalization and can avoid scanning the wider decoded string.
  if (!bytes.contains('\r')) {
    if (format && bytes.contains('\n'))
      detected.lineEnding = QStringLiteral("\n");
  } else {
    qsizetype crlfCount = 0, crCount = 0, lfCount = 0;
    QChar *data = text.data();
    qsizetype out = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
      if (data[i] == '\r') {
        if (i + 1 < text.size() && data[i + 1] == '\n') {
          ++crlfCount;
          ++i;
        } else {
          ++crCount;
        }
        data[out++] = QLatin1Char('\n');
      } else {
        if (data[i] == '\n')
          ++lfCount;
        data[out++] = data[i];
      }
    }
    text.truncate(out);
    if (crCount > crlfCount && crCount > lfCount) {
      detected.lineEnding = QStringLiteral("\r");
    } else if (crlfCount > lfCount) {
      detected.lineEnding = QStringLiteral("\r\n");
    } else if (lfCount > 0) {
      detected.lineEnding = QStringLiteral("\n");
    }
  }

  if (format) {
    *format = detected;
  }
  return text;
}

QByteArray encodeText(const QString &text, TextFormat *format,
                      bool *encodingChanged) {
  if (encodingChanged) {
    *encodingChanged = false;
  }

  TextFormat fallback;
  TextFormat &target = format ? *format : fallback;

  QString output = text;
  if (!target.lineEnding.isEmpty() && target.lineEnding != "\n") {
    output.replace(QLatin1Char('\n'), target.lineEnding);
  }

  if (target.encoding == TextEncoding::Latin1) {
    QStringEncoder encoder(QStringEncoder::Latin1);
    QByteArray bytes = encoder.encode(output);
    if (!encoder.hasError()) {
      return bytes;
    }
    target.encoding = TextEncoding::Utf8;
    target.hasBom = false;
    if (encodingChanged) {
      *encodingChanged = true;
    }
  }

  QByteArray bytes = output.toUtf8();
  if (target.hasBom) {
    bytes.prepend("\xEF\xBB\xBF");
  }
  return bytes;
}

bool writeFileAtomically(const QString &filePath, const QByteArray &data,
                         QString *errorString) {
  QSaveFile file(filePath);
  file.setDirectWriteFallback(false);
  if (!file.open(QIODevice::WriteOnly)) {
    if (errorString) {
      *errorString = file.errorString();
    }
    return false;
  }
  if (file.write(data) != data.size()) {
    if (errorString) {
      *errorString = file.errorString();
    }
    file.cancelWriting();
    return false;
  }
  if (!file.commit()) {
    if (errorString) {
      *errorString = file.errorString();
    }
    return false;
  }
  return true;
}

std::optional<FileContents> readFileCapped(const QString &filePath,
                                           qint64 maxBytes) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly))
    return std::nullopt;

  const qint64 total = file.size();
  // Enforce the limit even if the file grows between size() and read().
  const QByteArray bytes = maxBytes > 0 ? file.read(maxBytes) : file.readAll();
  const bool capped = maxBytes > 0 && !file.atEnd();
  // A short read must not become an editable buffer that could later
  // replace the complete file.
  if (file.error() != QFileDevice::NoError ||
      bytes.size() < (maxBytes > 0 ? qMin(maxBytes, total) : total)) {
    return std::nullopt;
  }
  return FileContents{bytes, capped};
}

QString readTextCapped(const QString &filePath, qint64 maxBytes,
                       bool *truncated, bool *ok, TextFormat *format) {
  const auto file = readFileCapped(filePath, maxBytes);
  if (truncated)
    *truncated = file && file->truncated;
  if (ok)
    *ok = file.has_value();
  return file ? decodeText(file->bytes, format, file->truncated) : QString();
}

} // namespace FileOpenGuard
