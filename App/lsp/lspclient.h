#ifndef LSPCLIENT_H
#define LSPCLIENT_H

#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <functional>
#include <optional>

class ServerProcess;

struct LspPosition {
  int line;
  int character;

  QJsonObject toJson() const {
    QJsonObject obj;
    obj["line"] = line;
    obj["character"] = character;
    return obj;
  }

  static LspPosition fromJson(const QJsonObject &obj) {
    return {obj["line"].toInt(), obj["character"].toInt()};
  }
};

struct LspRange {
  LspPosition start;
  LspPosition end;

  QJsonObject toJson() const {
    QJsonObject obj;
    obj["start"] = start.toJson();
    obj["end"] = end.toJson();
    return obj;
  }

  static LspRange fromJson(const QJsonObject &obj) {
    return {LspPosition::fromJson(obj["start"].toObject()),
            LspPosition::fromJson(obj["end"].toObject())};
  }
};

struct LspLocation {
  QString uri;
  LspRange range;
};

enum class LspDiagnosticSeverity {
  Error = 1,
  Warning = 2,
  Information = 3,
  Hint = 4
};

struct LspDiagnostic {
  LspRange range;
  LspDiagnosticSeverity severity;
  QString code;
  QString source;
  QString message;
  // As the server sent it. Quick fixes need the parts that are not read here.
  QJsonObject raw{};
};

struct LspCompletionItem {
  QString label;
  int kind;
  QString detail;
  QString documentation;
  QString insertText;
  int insertTextFormat = 1;
  std::optional<LspRange> textEditRange;
  QString sortText;
  QString filterText;
};

struct LspParameterInfo {
  QString label;
  QString documentation;
};

struct LspSignatureInfo {
  QString label;
  QString documentation;
  QList<LspParameterInfo> parameters;
  int activeParameter;
};

struct LspSignatureHelp {
  QList<LspSignatureInfo> signatures;
  int activeSignature;
  int activeParameter;
};

enum class LspSymbolKind {
  File = 1,
  Module = 2,
  Namespace = 3,
  Package = 4,
  Class = 5,
  Method = 6,
  Property = 7,
  Field = 8,
  Constructor = 9,
  Enum = 10,
  Interface = 11,
  Function = 12,
  Variable = 13,
  Constant = 14,
  String = 15,
  Number = 16,
  Boolean = 17,
  Array = 18,
  Object = 19,
  Key = 20,
  Null = 21,
  EnumMember = 22,
  Struct = 23,
  Event = 24,
  Operator = 25,
  TypeParameter = 26
};

struct LspDocumentSymbol {
  QString name;
  QString detail;
  LspSymbolKind kind;
  LspRange range;
  LspRange selectionRange;
  QList<LspDocumentSymbol> children;
};

struct LspTextEdit {
  LspRange range;
  QString newText;
};

struct LspWorkspaceEdit {
  QMap<QString, QList<LspTextEdit>> changes;
  // It also creates, renames or deletes files, which is not supported. The
  // rest alone would lose code, so nothing of it may be applied.
  bool hasFileOperations = false;
};

namespace LspCodeActionKind {
inline const QString QuickFix = "quickfix";
inline const QString Refactor = "refactor";
inline const QString Source = "source";
inline const QString SourceOrganizeImports = "source.organizeImports";
} // namespace LspCodeActionKind

struct LspCodeAction {
  QString title;
  QString kind;
  QList<LspDiagnostic> diagnostics;
  LspWorkspaceEdit edit;
  bool isPreferred;
  QJsonObject command{}; // To run on the server, after any edit.
  QJsonObject raw{};     // To ask for the edit, if it was left out.
};

// Colours of a document as [line delta, start delta, length, type, modifiers].
struct LspSemanticLegend {
  QStringList types;
  QStringList modifiers;
};

struct LspInlayHint {
  LspPosition position;
  QString label;
  int kind = 0; // 1 is a type, 2 is a parameter name.
};

struct LspServerCapabilities {
  bool hoverProvider = false;
  bool completionProvider = false;
  bool definitionProvider = false;
  bool declarationProvider = false;
  bool typeDefinitionProvider = false;
  bool callHierarchyProvider = false;
  bool typeHierarchyProvider = false;
  bool referencesProvider = false;
  bool renameProvider = false;
  bool documentSymbolProvider = false;
  bool workspaceSymbolProvider = false;
  bool signatureHelpProvider = false;
  bool documentFormattingProvider = false;
  bool codeActionProvider = false;
  bool semanticTokensProvider = false;
  bool documentHighlightProvider = false;
  bool inlayHintProvider = false;
  bool codeActionResolve = false;
  LspSemanticLegend semanticLegend;
  QString signatureTriggers;
  int textDocumentSyncKind = 1;
  QStringList documentContentSchemes;
};

class LspClient : public QObject {
  Q_OBJECT

public:
  enum class State {
    Disconnected,
    Connecting,
    Initializing,
    Ready,
    ShuttingDown,
    Error
  };
  Q_ENUM(State)

  explicit LspClient(QObject *parent = nullptr);
  ~LspClient();

  bool start(const QString &program, const QStringList &arguments = {},
             const QString &workingDirectory = {},
             const QProcessEnvironment &environment =
                 QProcessEnvironment::systemEnvironment());

  void stop();

  State state() const;

  bool isReady() const;
  QString program() const;
  QString rootUri() const { return m_rootUri; }

  void didOpen(const QString &uri, const QString &languageId, int version,
               const QString &text);
  void didChange(const QString &uri, int version, const QString &text);
  void didSave(const QString &uri);
  void didClose(const QString &uri);

  int requestCompletion(const QString &uri, LspPosition position);

  static QList<QByteArray> extractMessages(QByteArray &buffer,
                                           int maxMessages = 100);

  int requestHover(const QString &uri, LspPosition position);
  int requestDefinition(const QString &uri, LspPosition position);
  int requestRename(const QString &uri, LspPosition position,
                    const QString &newName);

  int requestDeclaration(const QString &uri, LspPosition position);

  int requestTypeDefinition(const QString &uri, LspPosition position);
  int requestDocumentContent(const QString &uri);

  // Any other request. `done` is called once, with the error if it failed, and
  // not at all when `context` is gone or the request was cancelled.
  using Reply =
      std::function<void(const QJsonValue &result, const QString &error)>;
  int request(const QString &method, const QJsonObject &params,
              QObject *context, Reply done);
  // Pass the complete item back to the server, including its opaque data.
  // For types the outgoing direction means subtypes.
  int prepareHierarchy(bool types, const QString &uri, LspPosition position,
                       QObject *context, Reply done);
  int requestHierarchy(bool types, bool outgoing, const QJsonObject &item,
                       QObject *context, Reply done);
  // The error of a request that the server gave up because its view of the
  // project changed meanwhile. Asking again is what it expects.
  static QString outdatedError() { return QStringLiteral("content modified"); }
  void cancelRequest(int id);
  static QJsonObject positionParams(const QString &uri, LspPosition position);

  void setRootUri(const QString &rootUri);
  void setConfiguration(const QJsonObject &configuration);
  void setInitializationOptions(const QJsonObject &options);

  const LspServerCapabilities &serverCapabilities() const;

  bool supportsCapability(const QString &capability) const;

  static QList<LspLocation> parseLocations(const QJsonValue &result);
  static LspCompletionItem parseCompletionItem(const QJsonObject &obj);
  static LspWorkspaceEdit parseWorkspaceEdit(const QJsonObject &obj);
  static QList<LspTextEdit> parseTextEdits(const QJsonValue &value);
  static LspSignatureHelp parseSignatureHelp(const QJsonObject &obj);
  static QList<LspCodeAction> parseCodeActions(const QJsonValue &value);
  static QList<LspInlayHint> parseInlayHints(const QJsonValue &value);
  // The one change that turns `before` into `after`.
  static QJsonObject contentChange(const QString &before, const QString &after);

signals:
  void stateChanged(State state);
  void initialized();
  void error(const QString &message);

  void diagnosticsReceived(const QString &uri,
                           const QList<LspDiagnostic> &diagnostics,
                           int version);

  void completionReceived(int requestId, const QList<LspCompletionItem> &items);
  void hoverReceived(int requestId, const QString &contents);
  void requestFailed(int requestId, const QString &method,
                     const QString &message);
  void definitionReceived(int requestId, const QList<LspLocation> &locations);
  void renameReceived(int requestId, const LspWorkspaceEdit &workspaceEdit);
  void declarationReceived(int requestId, const QList<LspLocation> &locations);
  void typeDefinitionReceived(int requestId,
                              const QList<LspLocation> &locations);
  void documentContentReceived(int requestId, const QString &uri,
                               const QString &text);
  // The server wants files changed, for example by a command that it ran.
  // Connect directly, and set `applied` when it was done.
  void editRequested(const LspWorkspaceEdit &edit, bool *applied);
  // Colours or hints changed without an edit, as after loading a project.
  void refreshRequested();
  // An error or a warning that the server wants the user to see.
  void messageReceived(const QString &message);

private slots:
  void onReadyReadStandardOutput();
  void onReadyReadStandardError();
  void onProcessError(QProcess::ProcessError error);
  void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
  void sendRequest(const QString &method, const QJsonObject &params, int id);
  int sendTracked(const QString &method, const QJsonObject &params);
  void sendNotification(const QString &method, const QJsonObject &params);
  void sendResponse(const QJsonValue &id, const QJsonValue &result);
  void sendErrorResponse(const QJsonValue &id, int code,
                         const QString &message);
  void writeMessage(const QJsonObject &message);
  void handleMessage(const QJsonObject &message);
  void handleServerRequest(const QJsonValue &id, const QString &method,
                           const QJsonValue &params);
  void failPendingRequests(const QString &message);
  void handleResponse(int id, const QJsonValue &result,
                      const QJsonValue &error);
  void handleNotification(const QString &method, const QJsonObject &params);

  void doInitialize();
  void setState(State state);
  void cancelPendingCompletionRequest();
  void parseServerCapabilities(const QJsonObject &capabilities);

  ServerProcess *m_process;
  State m_state;
  int m_nextRequestId;
  QByteArray m_buffer;
  QMap<int, QString> m_pendingRequests;
  QMap<int, QString> m_pendingContentUris;
  struct Callback {
    QPointer<QObject> context;
    Reply done;
  };
  QMap<int, Callback> m_callbacks;
  // What the server has, to send only the difference.
  QMap<QString, QString> m_serverTexts;
  QString m_lastErrorOutput;
  QString m_rootUri;
  QJsonObject m_configuration;
  QJsonObject m_initializationOptions;
  int m_pendingCompletionRequestId = -1;
  LspServerCapabilities m_capabilities;
};

#endif
