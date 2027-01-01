#ifndef TERMINALSEARCH_H
#define TERMINALSEARCH_H

#include <QTextCursor>
#include <QTimer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QToolButton;

class TerminalSearch final : public QWidget {
  Q_OBJECT

public:
  explicit TerminalSearch(QPlainTextEdit *view, QWidget *parent);
  void open();

signals:
  void visibilityChanged();

protected:
  bool eventFilter(QObject *object, QEvent *event) override;

private:
  enum class Step { Restart, Next, Previous };
  void find(Step step);
  void highlight(const QTextCursor &match);
  void dismiss();

  QPlainTextEdit *m_view;
  QLineEdit *m_query;
  QToolButton *m_case;
  QLabel *m_status;
  QTextCursor m_match;
  QTimer m_refresh;
};

#endif
