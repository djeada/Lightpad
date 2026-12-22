#ifndef AIPANEL_H
#define AIPANEL_H

#include "../../ai/aibuiltintools.h"
#include "../../ai/aichathistory.h"
#include "../../ai/aiconversation.h"
#include "../../ai/aiextensions.h"
#include "../../ai/aimarkdown.h"
#include "../../settings/theme.h"

#include <QHash>
#include <QPair>
#include <QSet>
#include <QWidget>

class DatabaseManager;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class AiDiffView;
class AiTranscript;

// Chat and agent, in a dock. Owns the tools and everything they reach; the
// main window provides the editors through the workspace and the hooks.
class AiPanel : public QWidget {
  Q_OBJECT
public:
  struct Selection {
    AiDocument document;
    QString text;
    int startLine = 0;
    int endLine = 0;
  };
  struct Hooks {
    std::function<Selection()> selection; // Of the current editor.
    // Its file and the line of the cursor.
    std::function<QPair<QString, int>()> position;
    // Database access is optional.
    DatabaseManager *databases = nullptr;
  };

  AiPanel(AiService &service, AiWorkspace &workspace, Hooks hooks,
          QWidget *parent = nullptr);
  ~AiPanel() override;

  void applyTheme(const Theme &theme);
  void setContentFont(const QFont &font);
  // Another project was opened: the old conversation is saved and closed.
  void setProject(const QString &root);

  AiPathPolicy policy() const;
  AiContextBuilder builder(const AiPathPolicy &policy) const;

  void focusInput();
  // Shown above the conversation until it is replaced or closed.
  void setNotice(const QString &text);
  void attachSelection();
  void attachFile(const QString &path);
  void attachText(const QString &title, const QString &text,
                  AiContextItem::Kind kind = AiContextItem::Kind::Text);
  // Starts a message on the user's behalf, after they chose to.
  void ask(const QString &message, const AiContextBundle &context,
           AiConversation::Mode mode);
  // Explains a failing test and proposes repairs that are tested again.
  void repairTest(const AiTestTarget &target, const TestResult &failure);

  AiConversation &conversation() { return *m_chat; }
  AiToolHost &tools() { return *m_host; }
  AiExtensions &extensions() { return *m_extensions; }
  AiCheckpointStore &checkpoints() { return m_store; }
  AiTestRunner &testRunner() { return *m_runner; }

  // Shows the diff of the pending approval in full; the user may accept
  // only some of the files.
  void reviewPending();
  QString codeBlock(int entry, int block) const;
  // Opens the list of models that can be used for the current mode.
  void chooseModel();
  // Saved in the settings.
  void setAutoApprove(AiToolHost::AutoApprove what);

signals:
  void openLocationRequested(const QString &path, int line);
  void insertRequested(const QString &code);
  void editRequested(const QString &code);
  void sqlRequested(const QString &sql);
  void settingsRequested();
  void setupRequested();

protected:
  bool eventFilter(QObject *object, QEvent *event) override;

private:
  struct Attachment {
    enum class Kind { Selection, File, Diagnostics, Symbols, Text } kind;
    QString title;
    QString path;
    Selection selection;
    QString text;
    AiContextItem::Kind textKind = AiContextItem::Kind::Text;
  };

  void buildUi();
  void buildMenus();
  AiConversation::Mode mode() const;
  AiTask task() const;
  AiContextBundle buildContext(const QString &message) const;
  void send();
  void attach(const Attachment &attachment);
  void updateAttachments();
  void updateState();
  void updateUsage(); // The tokens of the whole chat.
  void fitInput();
  static void setFlag(QWidget *widget, const char *name, bool on);
  bool isLocal() const; // The server of the current mode.
  // Whether the model can look things up by itself.
  bool readsProject() const;
  QStringList suggestions() const;
  void updateCounts();
  void showApproval(const AiApproval &approval);
  void hideApproval();
  void previewContext();
  void openLink(const QUrl &url);
  void revertCheckpoint(const QString &id);
  void revertAll();
  void newChat();
  void openChat(const QString &id);
  void saveChat();
  void fillHistoryMenu();
  void fillModelMenu();
  void buildApprovalMenu();
  void search();
  void setPlan(const QJsonArray &steps);

  static QColor quietColor();
  AiMarkdown::Style textStyle() const;
  QString entryHtml(int index) const;
  void appendEntry(int index);
  void redrawLast();
  void redrawAll();

  AiService &m_service;
  AiWorkspace &m_workspace;
  Hooks m_hooks;
  AiCheckpointStore m_store;
  AiChatHistory m_history;
  AiTestRunner *m_runner;
  AiToolHost *m_host;
  AiConversation *m_chat;
  AiExtensions *m_extensions;
  std::shared_ptr<AiToolServices> m_toolServices;
  QString m_root;
  QString m_chatId;
  QList<Attachment> m_attachments;
  AiApproval m_approval;
  // Edits nobody looked at before, by checkpoint, to show them afterwards.
  QHash<QString, QString> m_unseenDiffs;
  QSet<int> m_expanded; // Steps whose whole output is shown.
  mutable QHash<QString, QString> m_highlighted; // Code, already coloured.
  Theme m_theme;
  QFont m_font;
  int m_textSize = 13;

  QComboBox *m_modeCombo;
  QToolButton *m_modelButton;
  QToolButton *m_autoButton;
  QToolButton *m_historyButton;
  QToolButton *m_newButton;
  QToolButton *m_moreButton;
  QLabel *m_titleLabel;
  QFrame *m_banner;
  QLabel *m_bannerText;
  QPushButton *m_bannerButton;
  QLabel *m_notice;
  QLabel *m_plan;
  AiTranscript *m_transcript;
  QFrame *m_approvalCard;
  QLabel *m_approvalTitle;
  QLabel *m_approvalWarning;
  QPlainTextEdit *m_approvalDetail;
  AiDiffView *m_approvalDiff;
  QPushButton *m_reviewButton;
  QPushButton *m_approveButton;
  QPushButton *m_refuseButton;
  QFrame *m_composer;
  QWidget *m_chips;
  QHBoxLayout *m_chipLayout;
  QToolButton *m_addButton;
  QToolButton *m_previewButton;
  QPlainTextEdit *m_input = nullptr;
  QLabel *m_stateLabel;
  QLabel *m_usageLabel;
  QToolButton *m_regenerateButton;
  QToolButton *m_pauseButton;
  QPushButton *m_sendButton;
  QTimer *m_redraw;
  QTimer *m_count;
};

#endif
