#ifndef AIGHOSTTEXT_H
#define AIGHOSTTEXT_H

#include "aiservice.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class TextArea;

// Suggests text at the cursor of one editor, drawn over it in grey. Nothing
// enters the document until the user accepts it. Apart from the completion
// popup, which comes first when both could be shown.
class AiGhostText : public QObject {
  Q_OBJECT
public:
  struct Stats {
    int requests = 0;
    int shown = 0;
    int discarded = 0; // Arrived after the editor had moved on.
    int cancelled = 0;
    int accepted = 0;
    qint64 lastLatencyMs = -1;
  };

  AiGhostText(TextArea *editor, AiService &service);
  ~AiGhostText() override;

  // Whether this file may be sent; asked before every request.
  void setFileFilter(std::function<bool(const QString &path)> allowed) {
    m_allowed = std::move(allowed);
  }

  // Without waiting, and also when automatic suggestions are off.
  void trigger();
  bool isShowing() const { return !m_text.isEmpty(); }
  QString text() const { return m_text; }
  void accept();
  void acceptWord();
  void dismiss();
  const Stats &stats() const { return m_stats; }

  static constexpr int MaxPrefix = 6000;
  static constexpr int MaxSuffix = 2000;

signals:
  void shown(const QString &text);
  void failed(const QString &message);
  void loading(); // A suggestion was asked for; the model is not ready yet.

protected:
  bool eventFilter(QObject *object, QEvent *event) override;

private:
  // Everything a suggestion depends on.
  struct Place {
    int position = -1;
    int revision = -1;
    QString uri;
    QString model;
    bool operator==(const Place &other) const {
      return position == other.position && revision == other.revision &&
             uri == other.uri && model == other.model;
    }
  };
  Place place() const;
  bool canSuggest(bool manual) const;
  void onChange(int position, int removed, int added);
  void onCursorMoved();
  void request(bool manual);
  void cancelRequest();
  void noteFailure(const QString &message, bool manual);
  void insert(const QString &text);
  void refresh();

  TextArea *m_editor;
  AiService &m_service;
  std::function<bool(const QString &)> m_allowed;
  QWidget *m_overlay;
  QTimer m_debounce;
  QPointer<AiReply> m_reply;
  Place m_requested;
  Place m_shownAt;
  QString m_text;
  QElapsedTimer m_clock;
  Stats m_stats;
  bool m_typed = false;
  bool m_inserting = false;
  int m_failures = 0;
  QElapsedTimer m_cooldown;
};

#endif
