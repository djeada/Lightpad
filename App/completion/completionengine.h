#ifndef COMPLETIONENGINE_H
#define COMPLETIONENGINE_H

#include "completioncontext.h"
#include "completionitem.h"
#include "completionproviderregistry.h"
#include <QHash>
#include <QList>
#include <QObject>
#include <QTimer>
#include <memory>

class CompletionEngine : public QObject {
  Q_OBJECT

public:
  explicit CompletionEngine(QObject *parent = nullptr);
  ~CompletionEngine();

  // Window-specific providers live with the engine. Shared extensions can
  // still register with CompletionProviderRegistry::instance().
  CompletionProviderRegistry &localProviders() { return m_localProviders; }
  QStringList triggerCharacters(const QString &languageId) const;

  void setLanguage(const QString &languageId);

  QString language() const { return m_languageId; }

  void requestCompletions(const CompletionContext &context);

  void cancelPendingRequests();

  bool isRequestPending() const { return !m_pendingProviders.isEmpty(); }

  void setMinimumPrefixLength(int length) { m_minPrefixLength = length; }
  int minimumPrefixLength() const { return m_minPrefixLength; }

  void setAutoTriggerDelay(int ms) { m_autoTriggerDelay = ms; }
  int autoTriggerDelay() const { return m_autoTriggerDelay; }

  void setMaxResults(int count) { m_maxResults = count; }
  int maxResults() const { return m_maxResults; }

  QList<CompletionItem> filterResults(const QString &prefix) const;

  QList<CompletionItem> lastResults() const { return m_lastResults; }

signals:

  void completionsReady(const QList<CompletionItem> &items);

  void completionsFailed(const QString &error);

private slots:
  void onResponseTimeout();

private:
  void collectProviderResults(int requestId, const QString &providerId,
                              const QList<CompletionItem> &items);
  void mergeAndSortResults();
  void notifyResults();
  void executeCompletionRequest();

  QString m_languageId;
  CompletionContext m_currentContext;
  QList<CompletionItem> m_pendingItems;
  QList<CompletionItem> m_lastResults;
  CompletionProviderRegistry m_localProviders;
  QHash<QString, std::shared_ptr<ICompletionProvider>> m_pendingProviders;
  int m_currentRequestId = 0;

  int m_minPrefixLength = 2;
  int m_autoTriggerDelay = 150;
  int m_maxResults = 50;

  int m_responseTimeout = 2000;

  QTimer *m_debounceTimer;
  QTimer *m_responseTimer;
};

#endif
