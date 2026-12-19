#include "completionengine.h"
#include "../language/languagecatalog.h"
#include <QPointer>
#include <algorithm>
#include <utility>

CompletionEngine::CompletionEngine(QObject *parent)
    : QObject(parent), m_debounceTimer(new QTimer(this)),
      m_responseTimer(new QTimer(this)) {
  m_debounceTimer->setSingleShot(true);
  connect(m_debounceTimer, &QTimer::timeout, this,
          &CompletionEngine::executeCompletionRequest);

  m_responseTimer->setSingleShot(true);
  connect(m_responseTimer, &QTimer::timeout, this,
          &CompletionEngine::onResponseTimeout);
}

CompletionEngine::~CompletionEngine() { cancelPendingRequests(); }

void CompletionEngine::setLanguage(const QString &languageId) {
  m_languageId = LanguageCatalog::normalize(languageId);
}

QStringList
CompletionEngine::triggerCharacters(const QString &languageId) const {
  auto triggers = m_localProviders.allTriggerCharacters(languageId);
  triggers.append(
      CompletionProviderRegistry::instance().allTriggerCharacters(languageId));
  triggers.removeDuplicates();
  return triggers;
}

void CompletionEngine::requestCompletions(const CompletionContext &context) {
  // Retire the previous request now, including while the debounce timer runs.
  cancelPendingRequests();
  m_currentContext = context;
  m_lastResults.clear();
  if (context.isAutoComplete && context.prefix.length() < m_minPrefixLength) {
    emit completionsReady({});
  } else if (context.isAutoComplete) {
    m_debounceTimer->start(m_autoTriggerDelay);
  } else {
    executeCompletionRequest();
  }
}

void CompletionEngine::executeCompletionRequest() {
  m_pendingItems.clear();
  QString langId =
      m_currentContext.languageId.isEmpty()
          ? m_languageId
          : LanguageCatalog::normalize(m_currentContext.languageId);
  if (langId.isEmpty())
    langId = m_currentContext.languageId.trimmed().toLower();

  auto providers = m_localProviders.providersForLanguage(langId);
  const auto shared =
      CompletionProviderRegistry::instance().providersForLanguage(langId);
  for (const auto &provider : shared) {
    if (!m_localProviders.getProvider(provider->id()))
      providers.append(provider);
  }
  if (providers.isEmpty()) {
    emit completionsReady({});
    return;
  }

  // Register everyone before calling the first provider. Replies can be
  // synchronous, and a provider can outlive the requesting window.
  for (const auto &provider : providers)
    m_pendingProviders.insert(provider->id(), provider);
  m_responseTimer->start(m_responseTimeout);
  const int requestId = m_currentRequestId;
  QPointer<CompletionEngine> engine(this);
  for (const auto &provider : providers) {
    if (!engine || requestId != m_currentRequestId)
      return;
    provider->requestCompletions(
        m_currentContext, [engine, requestId, id = provider->id()](
                              const QList<CompletionItem> &items) {
          if (engine)
            engine->collectProviderResults(requestId, id, items);
        });
  }
}

void CompletionEngine::cancelPendingRequests() {
  m_debounceTimer->stop();
  m_responseTimer->stop();
  ++m_currentRequestId;
  const auto pending = std::exchange(m_pendingProviders, {});
  for (const auto &provider : pending)
    provider->cancelPendingRequests();
}

void CompletionEngine::collectProviderResults(
    int requestId, const QString &providerId,
    const QList<CompletionItem> &items) {
  if (requestId != m_currentRequestId || !m_pendingProviders.remove(providerId))
    return;
  m_pendingItems.append(items);
  if (m_pendingProviders.isEmpty()) {
    m_responseTimer->stop();
    mergeAndSortResults();
    notifyResults();
  }
}

void CompletionEngine::onResponseTimeout() {
  if (m_pendingProviders.isEmpty())
    return;
  cancelPendingRequests();
  mergeAndSortResults();
  notifyResults();
}

void CompletionEngine::mergeAndSortResults() {

  QMap<QString, CompletionItem> uniqueItems;

  for (const CompletionItem &item : m_pendingItems) {
    QString key = item.label.toLower();
    if (!uniqueItems.contains(key) ||
        item.priority < uniqueItems[key].priority) {
      uniqueItems[key] = item;
    }
  }

  m_lastResults = uniqueItems.values();

  std::sort(m_lastResults.begin(), m_lastResults.end());

  if (m_lastResults.size() > m_maxResults) {
    m_lastResults = m_lastResults.mid(0, m_maxResults);
  }
}

void CompletionEngine::notifyResults() { emit completionsReady(m_lastResults); }

QList<CompletionItem>
CompletionEngine::filterResults(const QString &prefix) const {
  if (prefix.isEmpty()) {
    return m_lastResults;
  }

  QList<CompletionItem> filtered;
  for (const CompletionItem &item : m_lastResults) {
    if (item.effectiveFilterText().startsWith(prefix, Qt::CaseInsensitive)) {
      filtered.append(item);
    }
  }

  return filtered;
}
