#include "completionengine.h"
#include "../language/languagecatalog.h"
#include <QHash>
#include <QPointer>
#include <QSet>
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

namespace {

// How well an item fits what was typed: smaller is better, -1 is not at all.
int matchRank(const CompletionItem &item, const QString &prefix) {
  if (prefix.isEmpty())
    return 0;
  const QString text = item.effectiveFilterText();
  // A server may leave out the sign in front of a variable.
  if (const QChar sign = prefix[0];
      !sign.isLetterOrNumber() && sign != '_' && !text.startsWith(sign))
    return matchRank(item, prefix.mid(1));
  if (text.startsWith(prefix))
    return 0;
  if (text.startsWith(prefix, Qt::CaseInsensitive))
    return 1;
  // Servers may add a bullet or a scope in front, and match "gn" in "getName".
  if (text.contains(prefix, Qt::CaseInsensitive))
    return 2;
  qsizetype at = 0;
  for (const QChar c : prefix) {
    at = text.indexOf(c, at, Qt::CaseInsensitive);
    if (at < 0)
      return -1;
    ++at;
  }
  return 3;
}

} // namespace

void CompletionEngine::mergeAndSortResults() {
  struct Candidate {
    int rank;
    CompletionItem item;
  };
  QList<Candidate> candidates;
  // One provider may offer a label more than once, as for overloads. Between
  // providers, the one with the better priority keeps it.
  QHash<QString, QPair<int, QString>> owners;
  for (const CompletionItem &item : m_pendingItems) {
    const auto owner = owners.constFind(item.label);
    if (owner == owners.constEnd() || item.priority < owner->first)
      owners[item.label] = {item.priority, item.providerId};
  }
  QSet<QStringList> seen;
  for (const CompletionItem &item : m_pendingItems) {
    const int rank = matchRank(item, m_currentContext.prefix);
    if (rank < 0 || owners.value(item.label).second != item.providerId)
      continue;
    const QStringList key{item.label, item.insertText, item.detail};
    if (seen.contains(key))
      continue;
    seen.insert(key);
    candidates.append({rank, item});
  }

  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const Candidate &a, const Candidate &b) {
                     return a.rank != b.rank ? a.rank < b.rank
                                             : a.item < b.item;
                   });

  m_lastResults.clear();
  for (const Candidate &candidate : candidates) {
    if (m_lastResults.size() == m_maxResults)
      break;
    m_lastResults.append(candidate.item);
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
