#include "lspcompletionprovider.h"
#include <utility>

LspCompletionProvider::LspCompletionProvider(LspClient *client, QObject *parent)
    : QObject(parent) {
  setClient(client);
}

QStringList LspCompletionProvider::supportedLanguages() const { return {"*"}; }

QStringList LspCompletionProvider::triggerCharacters() const {

  return {".", "::", "->", "<"};
}

void LspCompletionProvider::setClient(LspClient *client) {
  if (client == m_client)
    return;
  cancelPendingRequests();
  if (m_client) {
    disconnect(m_client, &LspClient::completionReceived, this,
               &LspCompletionProvider::onCompletionReceived);
    disconnect(m_client, &LspClient::requestFailed, this,
               &LspCompletionProvider::onRequestFailed);
  }

  m_client = client;

  if (m_client) {
    connect(m_client, &LspClient::completionReceived, this,
            &LspCompletionProvider::onCompletionReceived);
    connect(m_client, &LspClient::requestFailed, this,
            &LspCompletionProvider::onRequestFailed);
  }
}

void LspCompletionProvider::requestCompletions(
    const CompletionContext &context,
    std::function<void(const QList<CompletionItem> &)> callback) {
  if (!isEnabled() || context.documentUri.isEmpty()) {
    callback({});
    return;
  }

  m_pendingCallback = std::move(callback);
  m_pendingId = m_client->requestCompletion(context.documentUri,
                                            {context.line, context.column});
}

void LspCompletionProvider::resolveItem(
    const CompletionItem &item,
    std::function<void(const CompletionItem &)> callback) {

  callback(item);
}

void LspCompletionProvider::cancelPendingRequests() {
  m_pendingCallback = {};
  m_pendingId = -1;
}

void LspCompletionProvider::onCompletionReceived(
    int requestId, const QList<LspCompletionItem> &items) {
  if (!m_pendingCallback || requestId != m_pendingId)
    return;
  QList<CompletionItem> completionItems;
  completionItems.reserve(items.size());
  for (const auto &item : items)
    completionItems.append(convertItem(item));
  finishRequest(completionItems);
}

void LspCompletionProvider::onRequestFailed(int requestId,
                                            const QString &method,
                                            const QString &) {
  if (m_pendingCallback && requestId == m_pendingId &&
      method == QLatin1String("textDocument/completion"))
    finishRequest({});
}

void LspCompletionProvider::finishRequest(const QList<CompletionItem> &items) {
  m_pendingId = -1;
  auto callback = std::exchange(m_pendingCallback, {});
  callback(items);
}

CompletionItem
LspCompletionProvider::convertItem(const LspCompletionItem &lspItem) const {
  CompletionItem item;
  item.label = lspItem.label;
  item.insertText = lspItem.insertText.isEmpty() && !lspItem.textEditRange
                        ? lspItem.label
                        : lspItem.insertText;
  if (lspItem.textEditRange) {
    const auto &range = *lspItem.textEditRange;
    item.textEditRange =
        CompletionItem::EditRange{range.start.line, range.start.character,
                                  range.end.line, range.end.character};
  }
  item.sortText = lspItem.sortText;
  item.filterText = lspItem.filterText;
  item.detail = lspItem.detail;
  item.documentation = lspItem.documentation;
  item.kind = convertKind(lspItem.kind);
  item.priority = basePriority();
  item.providerId = id();

  item.isSnippet = lspItem.insertTextFormat == 2;

  return item;
}

CompletionItemKind LspCompletionProvider::convertKind(int lspKind) const {

  if (lspKind >= 1 && lspKind <= 25) {
    return static_cast<CompletionItemKind>(lspKind);
  }
  return CompletionItemKind::Text;
}
