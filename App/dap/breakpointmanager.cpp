#include "breakpointmanager.h"
#include "../core/logging/logger.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>

namespace {
QString normalizePath(const QString &path) {
  if (path.isEmpty()) {
    return path;
  }
  QFileInfo fi(path);
  const QString canonical = fi.canonicalFilePath();
  if (!canonical.isEmpty()) {
    return QDir::cleanPath(canonical);
  }
  if (fi.isAbsolute()) {
    // The file may have been renamed a moment ago.
    const QString folder = QFileInfo(fi.absolutePath()).canonicalFilePath();
    if (!folder.isEmpty()) {
      return QDir::cleanPath(folder + QLatin1Char('/') + fi.fileName());
    }
    return QDir::cleanPath(fi.absoluteFilePath());
  }
  return QDir::cleanPath(path);
}
} // namespace

BreakpointManager &BreakpointManager::instance() {
  static BreakpointManager instance;
  return instance;
}

BreakpointManager::BreakpointManager()
    : QObject(nullptr), m_nextId(1), m_nextFunctionBpId(1), m_nextDataBpId(1),
      m_dapClient(nullptr) {}

Breakpoint BreakpointManager::toggleBreakpoint(const QString &filePath,
                                               int line) {
  const Breakpoint existing = breakpointAt(filePath, line);
  if (existing.id > 0) {
    const QList<Breakpoint> breakpoints = breakpointsForFile(filePath);
    for (const Breakpoint &bp : breakpoints) {
      if (bp.displayLine() == line || bp.id == existing.id) {
        removeBreakpoint(bp.id);
      }
    }
    return existing;
  } else {
    Breakpoint bp;
    bp.filePath = filePath;
    bp.line = line;
    bp.enabled = true;
    bp.id = addBreakpoint(bp);
    return bp;
  }
}

int BreakpointManager::addBreakpoint(const Breakpoint &bp) {
  Breakpoint newBp = bp;
  newBp.id = m_nextId++;
  newBp.filePath = normalizePath(newBp.filePath);

  m_breakpoints[newBp.id] = newBp;
  m_fileBreakpoints[newBp.filePath].append(newBp.id);

  LOG_DEBUG(QString("Added breakpoint %1 at %2:%3")
                .arg(newBp.id)
                .arg(newBp.filePath)
                .arg(newBp.line));

  emit breakpointAdded(newBp);
  fileChanged(newBp.filePath);

  return newBp.id;
}

void BreakpointManager::removeBreakpoint(int id) {
  if (!m_breakpoints.contains(id)) {
    return;
  }

  Breakpoint bp = m_breakpoints.take(id);
  m_fileBreakpoints[bp.filePath].removeAll(id);

  if (m_fileBreakpoints[bp.filePath].isEmpty()) {
    m_fileBreakpoints.remove(bp.filePath);
  }

  LOG_DEBUG(QString("Removed breakpoint %1 at %2:%3")
                .arg(id)
                .arg(bp.filePath)
                .arg(bp.line));

  emit breakpointRemoved(id, bp.filePath, bp.line);
  fileChanged(bp.filePath);
}

void BreakpointManager::removeBreakpoint(const QString &filePath, int line) {
  Breakpoint bp = breakpointAt(filePath, line);
  if (bp.id > 0) {
    removeBreakpoint(bp.id);
  }
}

void BreakpointManager::shiftLines(const QString &filePath, int firstLine,
                                   bool fromLineStart, int lastLine,
                                   int delta) {
  const QString path = normalizePath(filePath);
  if (delta == 0 || !m_fileBreakpoints.contains(path)) {
    return;
  }
  const int newLastLine = lastLine + delta;
  const auto shifted = [&](int line) {
    if (line > lastLine ||
        (line == lastLine && (line > firstLine || fromLineStart))) {
      return line + delta;
    }
    return line > firstLine ? qMin(line, newLastLine) : line;
  };

  bool changed = false;
  QSet<int> taken;
  const QList<int> ids = m_fileBreakpoints.value(path);
  if (!m_savedLines.contains(path)) {
    QHash<int, int> &lines = m_savedLines[path];
    for (int id : ids)
      lines.insert(id, m_breakpoints.value(id).line);
  }
  for (int id : ids) {
    Breakpoint &bp = m_breakpoints[id];
    const int line = shifted(bp.line);
    if (taken.contains(line)) {
      // Its line was deleted, and another breakpoint is already there.
      m_breakpoints.remove(id);
      m_fileBreakpoints[path].removeAll(id);
      changed = true;
      continue;
    }
    taken.insert(line);
    if (line != bp.line) {
      bp.line = line;
      if (bp.boundLine > 0) {
        bp.boundLine = shifted(bp.boundLine);
      }
      changed = true;
    }
  }
  if (changed) {
    // A running program still has the old lines, so the debugger is not told.
    emit breakpointsMoved(path);
  }
}

void BreakpointManager::keepMovedLines(const QString &filePath) {
  m_savedLines.remove(normalizePath(filePath));
}

void BreakpointManager::restoreMovedLines(const QString &filePath) {
  const QString path = normalizePath(filePath);
  const QHash<int, int> lines = m_savedLines.take(path);
  bool changed = false;
  for (auto it = lines.begin(); it != lines.end(); ++it) {
    const auto bp = m_breakpoints.find(it.key());
    if (bp == m_breakpoints.end() || bp->line == it.value())
      continue;
    if (bp->boundLine > 0)
      bp->boundLine += it.value() - bp->line;
    bp->line = it.value();
    changed = true;
  }
  if (changed)
    emit breakpointsMoved(path);
}

void BreakpointManager::retargetPaths(const QString &oldPath,
                                      const QString &newPath) {
  const QString from = normalizePath(oldPath);
  const QString to = normalizePath(newPath);
  const QStringList paths = m_fileBreakpoints.keys();
  for (const QString &path : paths) {
    if (path != from && !path.startsWith(from + QLatin1Char('/'))) {
      continue;
    }
    const QString target = to + path.mid(from.size());
    const QList<int> ids = m_fileBreakpoints.take(path);
    for (int id : ids) {
      m_breakpoints[id].filePath = target;
    }
    m_fileBreakpoints[target].append(ids);
    if (const auto lines = m_savedLines.find(path); lines != m_savedLines.end())
      m_savedLines.insert(target, m_savedLines.take(path));
    emit breakpointsMoved(path);
    emit breakpointsMoved(target);
  }
}

void BreakpointManager::clearAll() { loadFromJson({}); }

void BreakpointManager::clearFile(const QString &filePath) {
  const QString normalizedPath = normalizePath(filePath);
  QList<int> ids = m_fileBreakpoints.take(normalizedPath);

  for (int id : ids) {
    Breakpoint bp = m_breakpoints.take(id);
    emit breakpointRemoved(id, normalizedPath, bp.line);
  }

  fileChanged(normalizedPath);
}

Breakpoint BreakpointManager::breakpoint(int id) const {
  return m_breakpoints.value(id);
}

QList<Breakpoint>
BreakpointManager::breakpointsForFile(const QString &filePath) const {
  QList<Breakpoint> result;
  QList<int> ids = m_fileBreakpoints.value(normalizePath(filePath));
  for (int id : ids) {
    result.append(m_breakpoints.value(id));
  }
  return result;
}

QList<Breakpoint> BreakpointManager::allBreakpoints() const {
  return m_breakpoints.values();
}

bool BreakpointManager::hasBreakpoint(const QString &filePath, int line) const {
  return breakpointAt(filePath, line).id > 0;
}

Breakpoint BreakpointManager::breakpointAt(const QString &filePath,
                                           int line) const {
  Breakpoint displayed;
  Breakpoint requested;
  const QList<int> ids = m_fileBreakpoints.value(normalizePath(filePath));
  for (int id : ids) {
    const Breakpoint &bp = m_breakpoints.value(id);
    if (bp.displayLine() == line && (displayed.id <= 0 || bp.enabled)) {
      displayed = bp;
    }
    if (bp.line == line) {
      requested = bp;
    }
  }
  return displayed.id > 0 ? displayed : requested;
}

bool BreakpointManager::canSync() const {
  return m_dapClient && m_dapClient->acceptsBreakpoints();
}

void BreakpointManager::fileChanged(const QString &filePath) {
  emit fileBreakpointsChanged(filePath);
  if (canSync()) {
    syncFileBreakpoints(filePath);
  }
}

void BreakpointManager::setEnabled(int id, bool enabled) {
  if (!m_breakpoints.contains(id)) {
    return;
  }

  m_breakpoints[id].enabled = enabled;
  emit breakpointChanged(m_breakpoints[id]);
  fileChanged(m_breakpoints[id].filePath);
}

void BreakpointManager::setCondition(int id, const QString &condition) {
  if (!m_breakpoints.contains(id)) {
    return;
  }

  m_breakpoints[id].condition = condition;
  m_breakpoints[id].isLogpoint = !m_breakpoints[id].logMessage.isEmpty();
  emit breakpointChanged(m_breakpoints[id]);
  fileChanged(m_breakpoints[id].filePath);
}

void BreakpointManager::setHitCondition(int id, const QString &hitCondition) {
  if (!m_breakpoints.contains(id)) {
    return;
  }

  m_breakpoints[id].hitCondition = hitCondition;
  emit breakpointChanged(m_breakpoints[id]);
  fileChanged(m_breakpoints[id].filePath);
}

void BreakpointManager::setLogMessage(int id, const QString &message) {
  if (!m_breakpoints.contains(id)) {
    return;
  }

  m_breakpoints[id].logMessage = message;
  m_breakpoints[id].isLogpoint = !message.isEmpty();
  emit breakpointChanged(m_breakpoints[id]);
  fileChanged(m_breakpoints[id].filePath);
}

void BreakpointManager::setDapClient(DapClient *client) {
  if (m_dapClient != client) {
    m_pendingBreakpointSyncs.clear();
    m_dapBreakpointIds.clear();

    if (m_dapClient)
      m_sessionDataBreakpoints[m_dapClient] = m_dataBreakpoints;
    m_dataBreakpoints = m_sessionDataBreakpoints.value(client);
    if (client && !m_sessionDataBreakpoints.contains(client)) {
      m_sessionDataBreakpoints.insert(client, {});
      connect(client, &DapClient::restarting, this, [this, client]() {
        // The new run binds its breakpoints again, possibly elsewhere.
        if (client == m_dapClient) {
          resetVerification();
        }
      });
      connect(client, &QObject::destroyed, this, [this, client]() {
        m_sessionDataBreakpoints.remove(client);
        if (!m_dapClient) {
          m_dataBreakpoints.clear();
          emit dataBreakpointsChanged();
        }
      });
    }
    m_dapClient = client;
    emit dataBreakpointsChanged();
    // What is shown as bound belongs to the session that was in focus before.
    if (canSync()) {
      resetVerification();
      syncAllBreakpoints();
    }
    return;
  }
  m_dapClient = client;
}

void BreakpointManager::syncAllBreakpoints() {
  if (!m_dapClient) {
    return;
  }

  LOG_DEBUG("Syncing all breakpoints with debug adapter");

  for (const QString &filePath : m_fileBreakpoints.keys()) {
    syncFileBreakpoints(filePath);
  }

  syncFunctionBreakpoints();
  syncDataBreakpoints();

  if (!m_enabledExceptionFilters.isEmpty()) {
    m_dapClient->setExceptionBreakpoints(m_enabledExceptionFilters);
  }
}

void BreakpointManager::syncFileBreakpoints(const QString &filePath) {
  if (!m_dapClient) {
    return;
  }

  QList<DapSourceBreakpoint> dapBreakpoints;
  QList<int> sentIds;
  QList<Breakpoint> bps = breakpointsForFile(filePath);

  for (const Breakpoint &bp : bps) {
    if (bp.enabled) {
      dapBreakpoints.append(toSourceBreakpoint(bp));
      sentIds.append(bp.id);
    }
  }

  const QString normalizedPath = normalizePath(filePath);
  QList<QList<int>> &pendingSyncs = m_pendingBreakpointSyncs[normalizedPath];
  pendingSyncs.append(sentIds);
  while (pendingSyncs.size() > 16) {
    pendingSyncs.removeFirst();
  }
  m_dapClient->setBreakpoints(normalizedPath, dapBreakpoints);
}

void BreakpointManager::applyVerification(Breakpoint &bp,
                                          const DapBreakpoint &dapBp) {
  bp.verified = dapBp.verified;
  bp.verificationMessage = dapBp.message;
  if (dapBp.line > 0) {
    bp.boundLine = dapBp.line;
  }
  if (dapBp.id > 0) {
    m_dapBreakpointIds[dapBp.id] = bp.id;
  }
  emit breakpointChanged(bp);
}

void BreakpointManager::updateVerification(
    const QString &filePath, const QList<DapBreakpoint> &verified) {
  const QString requestedPath = normalizePath(filePath);

  const int knownSingleId =
      verified.size() == 1 && verified.first().id > 0
          ? m_dapBreakpointIds.value(verified.first().id, 0)
          : 0;

  auto pendingIt = m_pendingBreakpointSyncs.find(requestedPath);
  if (pendingIt != m_pendingBreakpointSyncs.end()) {
    QList<QList<int>> &queue = pendingIt.value();
    int matchIndex = -1;
    for (int i = 0; i < queue.size(); ++i) {
      if (queue.at(i).size() == verified.size() &&
          (knownSingleId <= 0 || queue.at(i).contains(knownSingleId))) {
        matchIndex = i;
        break;
      }
    }
    if (matchIndex >= 0) {
      const QList<int> sentIds = queue.at(matchIndex);
      queue.erase(queue.begin(), queue.begin() + matchIndex + 1);
      if (queue.isEmpty()) {
        m_pendingBreakpointSyncs.erase(pendingIt);
      }
      for (int i = 0; i < sentIds.size(); ++i) {
        auto bpIt = m_breakpoints.find(sentIds.at(i));
        if (bpIt != m_breakpoints.end()) {
          applyVerification(bpIt.value(), verified.at(i));
        }
      }
      return;
    }
  }

  QList<int> ids = m_fileBreakpoints.value(filePath);
  if (ids.isEmpty()) {
    for (auto it = m_fileBreakpoints.constBegin();
         it != m_fileBreakpoints.constEnd(); ++it) {
      if (normalizePath(it.key()) == requestedPath) {
        ids = it.value();
        break;
      }
    }
  }

  for (const DapBreakpoint &dapBp : verified) {
    if (dapBp.id > 0) {
      const int localId = m_dapBreakpointIds.value(dapBp.id, 0);
      auto bpIt = m_breakpoints.find(localId);
      if (localId > 0 && bpIt != m_breakpoints.end()) {
        applyVerification(bpIt.value(), dapBp);
        continue;
      }
    }

    if (dapBp.line <= 0) {
      continue;
    }
    for (int id : ids) {
      auto bpIt = m_breakpoints.find(id);
      if (bpIt == m_breakpoints.end()) {
        continue;
      }
      if (dapBp.line == bpIt->line || dapBp.line == bpIt->boundLine) {
        applyVerification(bpIt.value(), dapBp);
        break;
      }
    }
  }
}

void BreakpointManager::resetVerification() {
  m_pendingBreakpointSyncs.clear();
  m_dapBreakpointIds.clear();
  for (auto it = m_breakpoints.begin(); it != m_breakpoints.end(); ++it) {
    Breakpoint &bp = it.value();
    if (!bp.verified && bp.verificationMessage.isEmpty() && bp.boundLine <= 0) {
      continue;
    }
    bp.verified = false;
    bp.verificationMessage.clear();
    bp.boundLine = 0;
    emit breakpointChanged(bp);
  }
}

int BreakpointManager::addFunctionBreakpoint(const QString &functionName) {
  FunctionBreakpoint fbp;
  fbp.id = m_nextFunctionBpId++;
  fbp.functionName = functionName;
  fbp.enabled = true;

  m_functionBreakpoints[fbp.id] = fbp;
  emit functionBreakpointsChanged();

  if (canSync()) {
    syncFunctionBreakpoints();
  }

  return fbp.id;
}

void BreakpointManager::removeFunctionBreakpoint(int id) {
  if (m_functionBreakpoints.remove(id) <= 0) {
    return;
  }
  emit functionBreakpointsChanged();

  if (canSync()) {
    syncFunctionBreakpoints();
  }
}

void BreakpointManager::setFunctionBreakpointEnabled(int id, bool enabled) {
  auto it = m_functionBreakpoints.find(id);
  if (it == m_functionBreakpoints.end() || it->enabled == enabled) {
    return;
  }

  it->enabled = enabled;
  emit functionBreakpointsChanged();

  if (canSync()) {
    syncFunctionBreakpoints();
  }
}

QList<FunctionBreakpoint> BreakpointManager::allFunctionBreakpoints() const {
  return m_functionBreakpoints.values();
}

void BreakpointManager::syncFunctionBreakpoints() {
  if (!m_dapClient) {
    return;
  }

  QStringList functionNames;
  for (const FunctionBreakpoint &fbp : m_functionBreakpoints) {
    if (fbp.enabled) {
      functionNames.append(fbp.functionName);
    }
  }

  m_dapClient->setFunctionBreakpoints(functionNames);
}

void BreakpointManager::setDataBreakpointEnabled(int id, bool enabled) {
  auto it = m_dataBreakpoints.find(id);
  if (it == m_dataBreakpoints.end() || it->enabled == enabled) {
    return;
  }
  it->enabled = enabled;
  emit dataBreakpointsChanged();
  if (canSync()) {
    syncDataBreakpoints();
  }
}

void BreakpointManager::clearDataBreakpoints() {
  if (m_dataBreakpoints.isEmpty()) {
    return;
  }
  m_dataBreakpoints.clear();
  emit dataBreakpointsChanged();
}

int BreakpointManager::addDataBreakpoint(const QString &dataId,
                                         const QString &accessType,
                                         const QString &description) {
  for (const DataBreakpoint &existing : std::as_const(m_dataBreakpoints)) {
    if (existing.dataId == dataId && existing.accessType == accessType) {
      return existing.id;
    }
  }
  DataBreakpoint dbp;
  dbp.description = description;
  dbp.id = m_nextDataBpId++;
  dbp.dataId = dataId;
  dbp.accessType = accessType;
  dbp.enabled = true;

  m_dataBreakpoints[dbp.id] = dbp;

  LOG_DEBUG(QString("Added data breakpoint %1: %2 (%3)")
                .arg(dbp.id)
                .arg(dataId)
                .arg(accessType));

  emit dataBreakpointsChanged();

  if (canSync()) {
    syncDataBreakpoints();
  }

  return dbp.id;
}

void BreakpointManager::removeDataBreakpoint(int id) {
  if (m_dataBreakpoints.remove(id) > 0) {
    emit dataBreakpointsChanged();

    if (canSync()) {
      syncDataBreakpoints();
    }
  }
}

QList<DataBreakpoint> BreakpointManager::allDataBreakpoints() const {
  return m_dataBreakpoints.values();
}

void BreakpointManager::syncDataBreakpoints() {
  if (!m_dapClient) {
    return;
  }

  QList<QJsonObject> dataBreakpointList;
  for (const DataBreakpoint &dbp : m_dataBreakpoints) {
    if (dbp.enabled) {
      dataBreakpointList.append(dbp.toJson());
    }
  }

  m_dapClient->setDataBreakpoints(dataBreakpointList);

  LOG_DEBUG(
      QString("Syncing %1 data breakpoints").arg(dataBreakpointList.size()));
}

void BreakpointManager::setExceptionBreakpoints(const QStringList &filterIds) {
  // Reloading settings sets the same filters again; adapters need not hear it.
  if (filterIds == m_enabledExceptionFilters) {
    return;
  }
  m_enabledExceptionFilters = filterIds;

  emit exceptionBreakpointsChanged();

  if (canSync()) {
    m_dapClient->setExceptionBreakpoints(filterIds);
  }
}

QStringList BreakpointManager::enabledExceptionFilters() const {
  return m_enabledExceptionFilters;
}

DapSourceBreakpoint
BreakpointManager::toSourceBreakpoint(const Breakpoint &bp) const {
  DapSourceBreakpoint dapBp;
  dapBp.line = bp.line;
  dapBp.column = bp.column;
  dapBp.condition = bp.condition;
  dapBp.hitCondition = bp.hitCondition;
  dapBp.logMessage = bp.logMessage;
  return dapBp;
}

QJsonObject BreakpointManager::saveToJson() const {
  QJsonObject root;

  QJsonArray breakpointsArray;
  for (const Breakpoint &bp : m_breakpoints) {
    breakpointsArray.append(bp.toJson());
  }
  root["breakpoints"] = breakpointsArray;

  QJsonArray functionBpArray;
  for (const FunctionBreakpoint &fbp : m_functionBreakpoints) {
    QJsonObject obj;
    obj["id"] = fbp.id;
    obj["functionName"] = fbp.functionName;
    obj["enabled"] = fbp.enabled;
    obj["condition"] = fbp.condition;
    obj["hitCondition"] = fbp.hitCondition;
    functionBpArray.append(obj);
  }
  root["functionBreakpoints"] = functionBpArray;

  return root;
}

// Nothing is announced until the new state is complete: listeners save what
// they see, and a half-loaded state would replace the user's file.
void BreakpointManager::loadFromJson(const QJsonObject &json) {
  const QStringList previousFiles = m_fileBreakpoints.keys();
  const bool functionsChanged = !m_functionBreakpoints.isEmpty();
  const bool dataChanged = !m_dataBreakpoints.isEmpty();
  const bool exceptionsChanged = !m_enabledExceptionFilters.isEmpty();

  m_breakpoints.clear();
  m_fileBreakpoints.clear();
  m_savedLines.clear();
  m_functionBreakpoints.clear();
  m_dataBreakpoints.clear();
  for (auto it = m_sessionDataBreakpoints.begin();
       it != m_sessionDataBreakpoints.end(); ++it) {
    if (it.key() && it.key() != m_dapClient && it.key()->acceptsBreakpoints())
      it.key()->setDataBreakpoints({});
    it.value().clear();
  }

  const QJsonObject sourceBreakpoints = json["sourceBreakpoints"].toObject();
  if (!sourceBreakpoints.isEmpty()) {
    for (auto it = sourceBreakpoints.begin(); it != sourceBreakpoints.end();
         ++it) {
      const QString filePath = it.key();
      const QJsonArray bpArray = it.value().toArray();
      for (const QJsonValue &bpValue : bpArray) {
        const QJsonObject bpObj = bpValue.toObject();
        Breakpoint bp;
        bp.id = m_nextId++;
        bp.filePath = normalizePath(filePath);
        bp.line = bpObj["line"].toInt();
        bp.column = bpObj["column"].toInt();
        bp.enabled = bpObj["enabled"].toBool(true);
        bp.condition = bpObj["condition"].toString();
        bp.hitCondition = bpObj["hitCondition"].toString();
        bp.logMessage = bpObj["logMessage"].toString();
        bp.isLogpoint = !bp.logMessage.isEmpty();
        m_breakpoints[bp.id] = bp;
        m_fileBreakpoints[bp.filePath].append(bp.id);
      }
    }
  } else {
    const QJsonArray breakpointsArray = json["breakpoints"].toArray();
    for (const QJsonValue &val : breakpointsArray) {
      Breakpoint bp = Breakpoint::fromJson(val.toObject());
      bp.id = m_nextId++;
      bp.filePath = normalizePath(bp.filePath);
      m_breakpoints[bp.id] = bp;
      m_fileBreakpoints[bp.filePath].append(bp.id);
    }
  }

  QJsonArray functionBpArray = json["functionBreakpoints"].toArray();
  for (const QJsonValue &val : functionBpArray) {
    QJsonObject obj = val.toObject();
    FunctionBreakpoint fbp;
    fbp.id = m_nextFunctionBpId++;
    fbp.functionName = obj["functionName"].toString();
    fbp.enabled = obj["enabled"].toBool(true);
    fbp.condition = obj["condition"].toString();
    fbp.hitCondition = obj["hitCondition"].toString();
    m_functionBreakpoints[fbp.id] = fbp;
  }

  QJsonArray dataBpArray = json["dataBreakpoints"].toArray();
  for (const QJsonValue &val : dataBpArray) {
    const QJsonObject obj = val.toObject();
    DataBreakpoint dbp;
    dbp.id = m_nextDataBpId++;
    dbp.dataId = obj["dataId"].toString();
    dbp.accessType = obj["accessType"].toString("write");
    dbp.condition = obj["condition"].toString();
    dbp.hitCondition = obj["hitCondition"].toString();
    dbp.enabled = obj["enabled"].toBool(true);
    dbp.description = obj["description"].toString();
    m_dataBreakpoints[dbp.id] = dbp;
  }

  const QJsonObject exceptionBreakpoints =
      json["exceptionBreakpoints"].toObject();
  QStringList enabledExceptionFilters;
  for (auto it = exceptionBreakpoints.begin(); it != exceptionBreakpoints.end();
       ++it) {
    if (it.key().startsWith('_')) {
      continue;
    }
    if (it.value().toBool()) {
      enabledExceptionFilters.append(it.key());
    }
  }
  m_enabledExceptionFilters = enabledExceptionFilters;

  emit allBreakpointsCleared();
  if (canSync()) {
    for (const QString &file : previousFiles) {
      if (!m_fileBreakpoints.contains(file)) {
        syncFileBreakpoints(file);
      }
    }
  }
  for (const QString &file : m_fileBreakpoints.keys()) {
    fileChanged(file);
  }
  if (functionsChanged || !m_functionBreakpoints.isEmpty()) {
    emit functionBreakpointsChanged();
    if (canSync()) {
      syncFunctionBreakpoints();
    }
  }
  if (dataChanged || !m_dataBreakpoints.isEmpty()) {
    emit dataBreakpointsChanged();
    if (canSync()) {
      syncDataBreakpoints();
    }
  }
  if (exceptionsChanged || !m_enabledExceptionFilters.isEmpty()) {
    emit exceptionBreakpointsChanged();
    if (canSync()) {
      m_dapClient->setExceptionBreakpoints(m_enabledExceptionFilters);
    }
  }
}

bool BreakpointManager::saveToFile(const QString &filePath) {
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly)) {
    LOG_ERROR(QString("Failed to save breakpoints to: %1").arg(filePath));
    return false;
  }

  QJsonDocument doc(saveToJson());
  file.write(doc.toJson());
  return true;
}

bool BreakpointManager::loadFromFile(const QString &filePath) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }

  QJsonParseError error;
  QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);

  if (error.error != QJsonParseError::NoError) {
    LOG_ERROR(QString("Failed to parse breakpoints file: %1")
                  .arg(error.errorString()));
    return false;
  }

  loadFromJson(doc.object());
  return true;
}

void BreakpointManager::setWorkspaceFolder(const QString &folder) {
  m_workspaceFolder = folder;
}

QString BreakpointManager::lightpadBreakpointsPath() const {
  if (m_workspaceFolder.isEmpty()) {
    return QString();
  }
  return m_workspaceFolder + "/.lightpad/debug/breakpoints.json";
}

bool BreakpointManager::loadFromLightpadDir() {
  QString path = lightpadBreakpointsPath();
  if (path.isEmpty()) {
    LOG_WARNING("Cannot load breakpoints: workspace folder not set");
    return false;
  }

  QDir dir(m_workspaceFolder + "/.lightpad/debug");
  if (!dir.exists()) {
    dir.mkpath(".");
  }

  if (!QFile::exists(path)) {
    LOG_INFO("Creating default breakpoints.json in .lightpad/debug/");

    QJsonObject root;
    root["version"] = "1.0.0";
    root["_comment"] = "Breakpoints configuration. This file is auto-saved but "
                       "can be manually edited.";
    root["breakpoints"] = QJsonArray();
    root["functionBreakpoints"] = QJsonArray();
    root["dataBreakpoints"] = QJsonArray();

    QJsonObject exceptionBreakpoints;
    exceptionBreakpoints["uncaught"] = true;
    exceptionBreakpoints["raised"] = false;
    root["exceptionBreakpoints"] = exceptionBreakpoints;

    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
      QJsonDocument doc(root);
      file.write(doc.toJson(QJsonDocument::Indented));
    }
  }

  return loadFromFile(path);
}

bool BreakpointManager::saveToLightpadDir() {
  QString path = lightpadBreakpointsPath();
  if (path.isEmpty()) {
    LOG_WARNING("Cannot save breakpoints: workspace folder not set");
    return false;
  }

  QDir dir(m_workspaceFolder + "/.lightpad/debug");
  if (!dir.exists()) {
    dir.mkpath(".");
  }

  QJsonObject root;
  root["version"] = "1.0.0";
  root["_comment"] = "Breakpoints configuration. This file is auto-saved but "
                     "can be manually edited.";

  QJsonObject sourceBreakpoints;
  for (const QString &filePath : m_fileBreakpoints.keys()) {
    QJsonArray bpArray;
    for (int bpId : m_fileBreakpoints[filePath]) {
      if (m_breakpoints.contains(bpId)) {
        const Breakpoint &bp = m_breakpoints[bpId];
        QJsonObject bpObj;
        bpObj["line"] = bp.line;
        if (bp.column > 0)
          bpObj["column"] = bp.column;
        bpObj["enabled"] = bp.enabled;
        if (!bp.condition.isEmpty())
          bpObj["condition"] = bp.condition;
        if (!bp.hitCondition.isEmpty())
          bpObj["hitCondition"] = bp.hitCondition;
        if (bp.isLogpoint) {
          bpObj["logMessage"] = bp.logMessage;
        }
        bpArray.append(bpObj);
      }
    }
    if (!bpArray.isEmpty()) {
      sourceBreakpoints[filePath] = bpArray;
    }
  }
  root["sourceBreakpoints"] = sourceBreakpoints;

  QJsonArray functionBpArray;
  for (const FunctionBreakpoint &fbp : m_functionBreakpoints) {
    QJsonObject obj;
    obj["functionName"] = fbp.functionName;
    obj["enabled"] = fbp.enabled;
    if (!fbp.condition.isEmpty())
      obj["condition"] = fbp.condition;
    if (!fbp.hitCondition.isEmpty())
      obj["hitCondition"] = fbp.hitCondition;
    functionBpArray.append(obj);
  }
  root["functionBreakpoints"] = functionBpArray;

  QJsonArray dataBpArray;
  for (const DataBreakpoint &dbp : m_dataBreakpoints) {
    dataBpArray.append(dbp.toJson());
  }
  root["dataBreakpoints"] = dataBpArray;

  QJsonObject exceptionBreakpoints;
  exceptionBreakpoints["_comment"] =
      "Exception breakpoint filters. Set to true to enable.";
  for (const QString &filter : m_enabledExceptionFilters) {
    exceptionBreakpoints[filter] = true;
  }
  root["exceptionBreakpoints"] = exceptionBreakpoints;

  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    LOG_ERROR(QString("Failed to save breakpoints to: %1").arg(path));
    return false;
  }

  QJsonDocument doc(root);
  file.write(doc.toJson(QJsonDocument::Indented));

  LOG_INFO(QString("Saved breakpoints to %1").arg(path));
  return true;
}
