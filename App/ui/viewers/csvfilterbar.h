#ifndef CSVFILTERBAR_H
#define CSVFILTERBAR_H

#include "csvmodel.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QTimer;
class QToolButton;

class CsvFilterBar : public QWidget {
  Q_OBJECT

public:
  explicit CsvFilterBar(QWidget *parent = nullptr);

  CsvFilter filter() const;
  void setColumns(const CsvTableModel &model, bool keepColumn);
  void setText(const QString &text);
  void reset();
  void flush();

signals:
  void filterChanged();

private:
  void apply();

  QComboBox *m_column;
  QComboBox *m_mode;
  QLineEdit *m_text;
  QCheckBox *m_case;
  QToolButton *m_reset;
  QTimer *m_timer;
};

#endif
