#ifndef AICONTEXT_H
#define AICONTEXT_H

#include "aipathpolicy.h"
#include "aiworkspace.h"

#include <QJsonObject>

// One source that may go into a prompt, or the reason it does not.
struct AiContextItem {
  enum class Kind {
    Selection,
    File,
    Diagnostics,
    Symbols,
    Search,
    Text,
    Position // Which file is open, without its content.
  };
  Kind kind = Kind::File;
  QString title;
  QString path; // Absolute; empty when the item is not about one file.
  QString relative;
  int startLine = 0; // 1-based and inclusive; 0 for the whole file.
  int endLine = 0;
  QByteArray revision; // Of the whole file when the item was made.
  bool unsaved = false;
  QString text; // Exactly what is sent.
  int tokens = 0;
  int hidden = 0; // Credentials replaced by a placeholder.
  bool included = true;
  bool truncated = false;
  QString reason;

  QString location() const; // "src/a.cpp:10-20"
  // For the chat history: where it came from, not what it said.
  QJsonObject toReference() const;
  static AiContextItem fromReference(const QJsonObject &object);
};

struct AiContextBundle {
  QList<AiContextItem> items;
  int budget = 0;
  int used = 0;

  bool isEmpty() const;
  // The part of the prompt that carries the context; empty without any.
  QString render() const;
  // Titles of included files that have changed since.
  QStringList stale(const AiWorkspace &workspace) const;
};

// Collects context in the order it is added. Every item is kept, with a
// reason when it is left out, so the user can see both.
class AiContextBuilder {
public:
  AiContextBuilder(const AiWorkspace &workspace, const AiPathPolicy &policy,
                   int maxFileKb)
      : m_workspace(workspace), m_policy(policy), m_maxFileKb(maxFileKb) {}

  // Whole file, or the given lines.
  void addFile(const QString &path, int startLine = 0, int endLine = 0);
  // Text selected in an editor. Works without a project and for a file that
  // was never saved, since the user picked the text themselves; only files
  // that look like credentials are refused.
  void addSelection(const AiDocument &document, const QString &text,
                    int startLine, int endLine);
  void addDiagnostics(const QString &path);
  void addSymbols(const QString &path);
  // Tells the model where the user is, so that "this" means something.
  void addPosition(const QString &path, int line);
  void addText(const QString &title, const QString &text,
               AiContextItem::Kind kind = AiContextItem::Kind::Text);

  // Items are taken in order until the budget is used up; the first one that
  // does not fit is cut at a line, and later ones only if they fit whole.
  // The same input always gives the same result.
  AiContextBundle build(int tokenBudget) const;

  // An upper-side estimate; real tokenizers differ by model.
  static int estimateTokens(const QString &text);
  static constexpr int ItemOverhead = 24;

private:
  void omit(AiContextItem item, const QString &reason);
  void add(AiContextItem item, const QString &text);

  const AiWorkspace &m_workspace;
  const AiPathPolicy &m_policy;
  int m_maxFileKb;
  QList<AiContextItem> m_items;
};

// "@src/a.cpp", "@src/a.cpp:10-20" and "@\"with space.txt\"" in a message.
struct AiMention {
  QString path;
  int startLine = 0;
  int endLine = 0;
  static QList<AiMention> find(const QString &message);
};

#endif
