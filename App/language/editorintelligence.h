#ifndef EDITORINTELLIGENCE_H
#define EDITORINTELLIGENCE_H

#include "../lsp/lspclient.h"
#include "../syntax/pluginbasedsyntaxhighlighter.h"
#include <QHash>
#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>

class TextArea;

// Shows in the current editor what its language server knows: the colours of
// names, the other uses of the name at the cursor, the parameters of a call,
// inferred types, and fixes.
class EditorIntelligence : public QObject {
  Q_OBJECT

public:
  struct Host {
    // The server for a file, or null.
    std::function<LspClient *(const QString &filePath)> client;
    // Sends edits that are still waiting.
    std::function<void(const QString &filePath)> flush;
    // Returns the number of changes made.
    std::function<int(const LspWorkspaceEdit &edit)> applyEdit;
    std::function<void(const QString &message)> showStatus;
    std::function<void(const QString &title,
                       const QList<LspLocation> &locations)>
        showLocations;
  };

  EditorIntelligence(Host host, QObject *parent = nullptr);

  void setEditor(TextArea *editor);

  // Asks again for everything that depends on the text.
  void refresh();

  void findReferences();
  void showCodeActions();
  void showSignatureHelp();
  void setInlayHintsEnabled(bool enabled);
  bool inlayHintsEnabled() const { return m_inlayHints; }

  static QVector<SemanticToken>
  decodeSemanticTokens(const QJsonArray &data, const LspSemanticLegend &legend);
  // What to write after the lines, by line. Names come from the lines.
  static QMap<int, QString>
  hintsByLine(const QList<LspInlayHint> &hints,
              const std::function<QString(int line)> &lineText);
  static QString signatureHtml(const LspSignatureHelp &help,
                               const QColor &accent, const QColor &muted);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  LspClient *readyClient();
  void ask(const QString &method, const QJsonObject &params,
           std::function<void(const QJsonValue &)> done, int tries = 10);
  void textChanged();
  void cursorMoved();
  void requestSemanticTokens();
  void requestInlayHints();
  void requestOccurrences();
  void requestSignature(bool manual);
  void hideSignature();
  void runCodeAction(const LspCodeAction &action);
  LspPosition cursorPosition() const;

  Host m_host;
  QPointer<TextArea> m_editor;
  QString m_filePath;
  QTimer m_textTimer;
  QTimer m_cursorTimer;
  QTimer m_scrollTimer;
  QHash<QString, int> m_running; // Newest request of each method.
  QPointer<QLabel> m_signature;
  int m_signatureLine = -1;
  bool m_inlayHints = true;
};

#endif
