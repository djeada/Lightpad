#ifndef TERMINALVIEW_H
#define TERMINALVIEW_H

#include <QColor>
#include <QPlainTextEdit>

class TerminalHighlighter;

class TerminalView : public QPlainTextEdit {
  Q_OBJECT

public:
  explicit TerminalView(QWidget *parent = nullptr);

  void setVisualTheme(const QColor &background, const QColor &foreground,
                      const QColor &accent, const QColor &selection,
                      const QColor &border, const QColor &glow, bool scanlines,
                      qreal glowIntensity);
  void setDecorationsEnabled(bool enabled);
  enum class Caret { Native, Hidden, Block, Underline, Bar };
  void setCaret(Caret caret);
  void setPreeditText(const QString &text);
  QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  Caret m_caret = Caret::Native;
  QString m_preeditText;
  TerminalHighlighter *m_highlighter;
  QColor withAlpha(const QColor &color, qreal alpha) const;

  QColor m_background;
  QColor m_foreground;
  QColor m_accent;
  QColor m_selection;
  QColor m_border;
  QColor m_glow;
  bool m_scanlines;
  qreal m_glowIntensity;
};

#endif
