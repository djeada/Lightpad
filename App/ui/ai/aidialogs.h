#ifndef AIDIALOGS_H
#define AIDIALOGS_H

#include "../../ai/aichanges.h"
#include "../../ai/aicontext.h"
#include "../../ai/aiservice.h"
#include "../dialogs/styleddialog.h"

#include <functional>

class AiDiffView;
class QCheckBox;
class QListWidget;
class QPlainTextEdit;
class QTreeWidget;

// Per-file review of a proposed change. Files can be left out; accepting
// only returns the choice, it writes nothing.
class AiReviewDialog : public StyledDialog {
  Q_OBJECT
public:
  explicit AiReviewDialog(const AiChangeSet &changes,
                          QWidget *parent = nullptr);
  AiChangeSet accepted() const;

private:
  void showFile(int row);
  void updateButtons();

  AiChangeSet m_changes;
  QListWidget *m_files;
  AiDiffView *m_diff;
  QPushButton *m_apply;
};

// What is about to be sent, source by source.
class AiContextDialog : public StyledDialog {
  Q_OBJECT
public:
  // `rebuild` is asked again when the option changes; without an option
  // label the bundle is only shown.
  AiContextDialog(std::function<AiContextBundle(bool option)> rebuild,
                  const QString &destination, const QString &option,
                  bool confirm, QWidget *parent = nullptr);
  const AiContextBundle &bundle() const { return m_bundle; }

private:
  void refresh(bool option);

  std::function<AiContextBundle(bool)> m_rebuild;
  AiContextBundle m_bundle;
  QTreeWidget *m_items;
  QPlainTextEdit *m_text;
  QLabel *m_total;
};

// Rewrites a piece of text on instruction: ask, review the diff, apply.
class AiEditDialog : public StyledDialog {
  Q_OBJECT
public:
  struct Target {
    QString title;    // "main.cpp, lines 3-9"
    QString relative; // For the diff header and the prompt.
    QString language;
    QString text; // The whole document when the dialog was opened.
    int start = 0;
    int length = 0;
  };
  // `apply` checks that the document is unchanged and edits it.
  AiEditDialog(
      AiService &service, const Target &target,
      std::function<bool(const AiPatch::TextEdit &, QString *error)> apply,
      QWidget *parent = nullptr);
  ~AiEditDialog() override;

  // Skips the model: `code` is the replacement to review.
  void propose(const QString &code);
  void setInstruction(const QString &text);
  void generate();
  bool hasProposal() const { return m_ready; }

  static AiChatRequest buildRequest(const Target &target,
                                    const QString &instruction, int budget,
                                    QString *error);

private:
  void showResult(const QString &answer);
  void setMessage(const QString &text, bool error = false);
  void updateButtons();

  AiService &m_service;
  Target m_target;
  std::function<bool(const AiPatch::TextEdit &, QString *)> m_apply;
  QPlainTextEdit *m_instruction;
  AiDiffView *m_diff;
  QLabel *m_message;
  QPushButton *m_generateButton;
  QPushButton *m_applyButton;
  QPushButton *m_closeButton;
  QPointer<AiReply> m_reply;
  AiPatch::TextEdit m_edit;
  bool m_ready = false;
};

#endif
