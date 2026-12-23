#ifndef DOCUMENTTEXT_H
#define DOCUMENTTEXT_H

#include <QString>
#include <QTextDocument>

// The document's text with '\n' between lines. Unlike
// QTextDocument::toPlainText() this keeps no-break spaces, which toPlainText()
// turns into ordinary ones, and U+2028, which it turns into a line break:
// anything that is saved or compared with a file has to go through here.
inline QString documentText(const QTextDocument *document) {
  QString text = document->toRawText();
  // Plain integers: this runs over the whole text while typing.
  char16_t *unit = reinterpret_cast<char16_t *>(text.data());
  for (char16_t *end = unit + text.size(); unit != end; ++unit) {
    const char16_t c = *unit;
    if (c == 0x2029 || c == 0xfdd0 || c == 0xfdd1)
      *unit = u'\n';
  }
  return text;
}

#endif // DOCUMENTTEXT_H
