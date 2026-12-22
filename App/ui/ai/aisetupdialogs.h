#ifndef AISETUPDIALOGS_H
#define AISETUPDIALOGS_H

#include "../../ai/aibenchmark.h"
#include "../../ai/aiservice.h"
#include "../dialogs/styleddialog.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QSpinBox;
class QTableWidget;

// Adds or edits one model server.
class AiConnectionDialog : public StyledDialog {
  Q_OBJECT
public:
  AiConnectionDialog(AiService &service, const AiConnection &connection,
                     QWidget *parent = nullptr);
  AiConnection connection() const;

private:
  void update();
  void test();

  AiService &m_service;
  AiConnection m_connection;
  QLineEdit *m_name;
  QComboBox *m_type;
  QLineEdit *m_url;
  QLineEdit *m_keyVariable;
  QLineEdit *m_sessionKey;
  QCheckBox *m_approve;
  QLabel *m_message;
  QPushButton *m_test;
  QPushButton *m_save;
  QPointer<AiReply> m_reply;
};

// First-time setup: finds a model server on this computer, picks a model
// and tries it. Looks only at loopback addresses, and only on request.
class AiSetupDialog : public StyledDialog {
  Q_OBJECT
public:
  struct Candidate {
    QString name;
    QString provider;
    QUrl url;
  };
  explicit AiSetupDialog(AiService &service, QWidget *parent = nullptr);
  ~AiSetupDialog() override;
  // The usual ports of Ollama, LM Studio and llama.cpp.
  static QList<Candidate> defaultCandidates();
  void setCandidates(const QList<Candidate> &candidates) {
    m_candidates = candidates;
  }
  void search();

private:
  void setMessage(const QString &text, bool error = false);
  void found(const Candidate &candidate, const QList<AiModelInfo> &models);
  void save();
  void tryIt();
  void cancelReplies();

  AiService &m_service;
  QList<Candidate> m_candidates;
  QList<QPointer<AiReply>> m_replies;
  int m_open = 0;
  int m_found = 0;
  QLabel *m_message;
  QPushButton *m_search;
  QComboBox *m_model;
  QComboBox *m_completionModel;
  QPushButton *m_save;
  QPushButton *m_try;
  QPlainTextEdit *m_output;
};

// Compares models on this computer.
class AiWorkbenchDialog : public StyledDialog {
  Q_OBJECT
public:
  explicit AiWorkbenchDialog(AiService &service, QWidget *parent = nullptr);
  ~AiWorkbenchDialog() override;

private:
  void rebuildModels();
  void addRow(const AiMeasurement &measurement);
  void updateButtons();

  AiService &m_service;
  AiBenchmark m_benchmark;
  QList<AiMeasurement> m_results;
  QTableWidget *m_models;
  QTableWidget *m_table;
  QSpinBox *m_rounds;
  QPushButton *m_run;
  QPushButton *m_refresh;
  QPushButton *m_clear;
  QProgressBar *m_progress;
  QLabel *m_message;
};

#endif
