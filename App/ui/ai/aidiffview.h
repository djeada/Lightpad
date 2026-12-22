#ifndef AIDIFFVIEW_H
#define AIDIFFVIEW_H

#include <QPlainTextEdit>

// Shows a unified diff with coloured lines. Read-only.
class AiDiffView : public QPlainTextEdit {
  Q_OBJECT
public:
  explicit AiDiffView(QWidget *parent = nullptr);
  void setDiff(const QString &diff);
};

#endif
