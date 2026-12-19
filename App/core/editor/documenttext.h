#ifndef DOCUMENTTEXT_H
#define DOCUMENTTEXT_H

#include <QString>
#include <QTextDocument>

// The document's text with '\n' between lines. Unlike
// QTextDocument::toPlainText() this keeps no-break spaces, which toPlainText()
// turns into ordinary ones: anything that is saved or compared with a file has
// to go through here.
inline QString documentText(const QTextDocument *document) {
  QString text = document->toRawText();
  for (QChar &c : text) {
    if (c == QChar::ParagraphSeparator || c == QChar::LineSeparator ||
        c == QChar(0xfdd0) || c == QChar(0xfdd1)) {
      c = QLatin1Char('\n');
    }
  }
  return text;
}

#endif // DOCUMENTTEXT_H
