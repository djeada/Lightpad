#include "csvfilterbar.h"

#include "../widgets/flowlayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>

CsvFilterBar::CsvFilterBar(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("csvFilterBar"));
  auto *layout = new FlowLayout(this, 0, 8, 6);
  layout->setContentsMargins(10, 4, 10, 6);

  m_column = new QComboBox(this);
  m_column->setObjectName(QStringLiteral("csvFilterColumn"));
  m_column->setAccessibleName(tr("Filter column"));
  m_column->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_column->setMinimumContentsLength(12);
  m_column->addItem(tr("Any column"));
  layout->addWidget(m_column);

  m_mode = new QComboBox(this);
  m_mode->setObjectName(QStringLiteral("csvFilterMode"));
  m_mode->setAccessibleName(tr("Match rule"));
  using Mode = CsvFilter::Mode;
  const auto addMode = [this](const QString &name, Mode mode) {
    m_mode->addItem(name, int(mode));
  };
  addMode(tr("Contains"), Mode::Contains);
  addMode(tr("Equals"), Mode::Equals);
  addMode(tr("Starts with"), Mode::StartsWith);
  addMode(tr("Ends with"), Mode::EndsWith);
  addMode(tr("Is empty"), Mode::Empty);
  addMode(tr("Is not empty"), Mode::NotEmpty);
  addMode(tr("Less than"), Mode::Less);
  addMode(tr("At most"), Mode::AtMost);
  addMode(tr("Greater than"), Mode::Greater);
  addMode(tr("At least"), Mode::AtLeast);
  layout->addWidget(m_mode);

  m_text = new QLineEdit(this);
  m_text->setObjectName(QStringLiteral("csvFilter"));
  m_text->setAccessibleName(tr("Filter value"));
  m_text->setClearButtonEnabled(true);
  m_text->setMinimumWidth(180);
  layout->addWidget(m_text);

  m_case = new QCheckBox(tr("Match case"), this);
  m_case->setObjectName(QStringLiteral("csvFilterCase"));
  layout->addWidget(m_case);

  m_reset = new QToolButton(this);
  m_reset->setObjectName(QStringLiteral("csvFilterReset"));
  m_reset->setText(tr("Reset filter"));
  layout->addWidget(m_reset);

  m_timer = new QTimer(this);
  m_timer->setSingleShot(true);
  m_timer->setInterval(150);
  connect(m_text, &QLineEdit::textChanged, this, [this]() {
    m_reset->setEnabled(true);
    m_timer->start();
  });
  connect(m_timer, &QTimer::timeout, this, &CsvFilterBar::apply);
  connect(m_text, &QLineEdit::returnPressed, this, &CsvFilterBar::flush);
  connect(m_column, &QComboBox::currentIndexChanged, this, &CsvFilterBar::apply);
  connect(m_mode, &QComboBox::currentIndexChanged, this, &CsvFilterBar::apply);
  connect(m_case, &QCheckBox::toggled, this, &CsvFilterBar::apply);
  connect(m_reset, &QToolButton::clicked, this, &CsvFilterBar::reset);
  apply();
}

CsvFilter CsvFilterBar::filter() const {
  CsvFilter result;
  result.text = m_text->text();
  result.column = m_column->currentIndex() - 1;
  result.mode = static_cast<CsvFilter::Mode>(m_mode->currentData().toInt());
  result.sensitivity = m_case->isChecked() ? Qt::CaseSensitive
                                          : Qt::CaseInsensitive;
  return result;
}

void CsvFilterBar::setColumns(const CsvTableModel &model, bool keepColumn) {
  const QSignalBlocker blocker(m_column);
  const int selected = keepColumn ? m_column->currentIndex() : 0;
  m_column->clear();
  m_column->addItem(tr("Any column"));
  for (int c = 0; c < model.columnCount(); ++c) {
    // Position distinguishes duplicate names. Bound each label even if the
    // user has just made a very long data record the header.
    QString name = model.columnName(c).left(80);
    name.replace('\n', ' ').replace('\r', ' ');
    m_column->addItem(QStringLiteral("%1. %2").arg(c + 1).arg(name));
  }
  m_column->setCurrentIndex(selected < m_column->count() ? selected : 0);
  // The viewer applies this filter as part of the model reset.
  const QSignalBlocker silent(this);
  apply();
}

void CsvFilterBar::setText(const QString &text) {
  m_text->setText(text);
  apply();
}

void CsvFilterBar::reset() {
  const QSignalBlocker column(m_column);
  const QSignalBlocker mode(m_mode);
  const QSignalBlocker matchCase(m_case);
  m_column->setCurrentIndex(0);
  m_mode->setCurrentIndex(0);
  m_case->setChecked(false);
  setText(QString());
}

void CsvFilterBar::flush() {
  if (m_timer->isActive()) {
    apply();
  }
}

void CsvFilterBar::apply() {
  m_timer->stop();
  const auto rule = filter();
  m_text->setEnabled(rule.needsText());
  m_text->setPlaceholderText(!rule.needsText() ? QString()
                             : rule.isNumeric() ? tr("Number (e.g. 3.5)")
                                                : tr("Filter rows"));
  m_case->setEnabled(rule.needsText() && !rule.isNumeric());
  m_reset->setEnabled(rule.column >= 0 || !rule.text.isEmpty() ||
                      rule.mode != CsvFilter::Mode::Contains ||
                      m_case->isChecked());
  emit filterChanged();
}
