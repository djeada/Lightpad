#ifndef AITRANSCRIPT_H
#define AITRANSCRIPT_H

#include <QColor>
#include <QTextBrowser>

struct Theme;

// Shows a conversation as rich text, one entry after the other. Tables with
// a background colour are drawn as rounded cards.
class AiTranscript : public QTextBrowser {
  Q_OBJECT
public:
  explicit AiTranscript(QWidget *parent = nullptr);

  void setCardBorder(const QColor &color) { m_border = color; }
  // Shows only this, which is not an entry.
  void reset(const QString &html = QString());
  void addEntry(const QString &html);
  // Redraws the last entry, for example while it is being written.
  void replaceLast(const QString &html);

  // Code as HTML in the colours of the editor, or nothing if the language is
  // not known or the code is too long.
  static QString highlight(const QString &code, const QString &language,
                           const Theme &theme);

protected:
  // Answers must not make the transcript load anything.
  QVariant loadResource(int, const QUrl &) override { return {}; }
  void resizeEvent(QResizeEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

private:
  bool atEnd() const;
  static void insert(QTextCursor &cursor, const QString &html);
  void tidy();

  QColor m_border;
  int m_lastStart = 0; // Where the last entry begins.
};

#endif
