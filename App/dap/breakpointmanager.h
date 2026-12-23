#ifndef BREAKPOINTMANAGER_H
#define BREAKPOINTMANAGER_H

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include "dapclient.h"

struct Breakpoint {
  int id = 0;
  QString filePath;
  int line = 0;
  int column = 0;
  bool enabled = true;

  QString condition;
  QString hitCondition;

  QString logMessage;
  bool isLogpoint = false;

  bool verified = false;
  QString verificationMessage;
  int boundLine = 0;

  int displayLine() const {
    return verified && boundLine > 0 ? boundLine : line;
  }

  QJsonObject toJson() const {
    QJsonObject obj;
    obj["id"] = id;
    obj["filePath"] = filePath;
    obj["line"] = line;
    obj["column"] = column;
    obj["enabled"] = enabled;
    obj["condition"] = condition;
    obj["hitCondition"] = hitCondition;
    obj["logMessage"] = logMessage;
    obj["isLogpoint"] = isLogpoint;
    return obj;
  }

  static Breakpoint fromJson(const QJsonObject &obj) {
    Breakpoint bp;
    bp.id = obj["id"].toInt();
    bp.filePath = obj["filePath"].toString();
    bp.line = obj["line"].toInt();
    bp.column = obj["column"].toInt();
    bp.enabled = obj["enabled"].toBool(true);
    bp.condition = obj["condition"].toString();
    bp.hitCondition = obj["hitCondition"].toString();
    bp.logMessage = obj["logMessage"].toString();
    bp.isLogpoint = obj["isLogpoint"].toBool();
    return bp;
  }
};

struct FunctionBreakpoint {
  int id = 0;
  QString functionName;
  bool enabled = true;
  QString condition;
  QString hitCondition;
  bool verified = false;
};

struct DataBreakpoint {
  int id = 0;
  QString dataId;
  QString accessType;
  QString condition;
  QString hitCondition;
  bool enabled = true;
  bool verified = false;
  QString description;

  QJsonObject toJson() const {
    QJsonObject obj;
    obj["dataId"] = dataId;
    obj["accessType"] = accessType;
    if (!condition.isEmpty())
      obj["condition"] = condition;
    if (!hitCondition.isEmpty())
      obj["hitCondition"] = hitCondition;
    return obj;
  }
};

struct ExceptionBreakpoint {
  QString filterId;
  QString filterLabel;
  bool enabled = false;
  QString condition;
};

class BreakpointManager : public QObject {
  Q_OBJECT

public:
  static BreakpointManager &instance();

  Breakpoint toggleBreakpoint(const QString &filePath, int line);

  int addBreakpoint(const Breakpoint &bp);

  void removeBreakpoint(int id);

  void removeBreakpoint(const QString &filePath, int line);

  // Keeps breakpoints on their code after an edit. Lines count from 1: the text
  // from (firstLine, start or middle of the line) up to lastLine was replaced,
  // and what followed has moved by delta lines.
  void shiftLines(const QString &filePath, int firstLine, bool fromLineStart,
                  int lastLine, int delta);

  // The file was saved, so the code is where its breakpoints are now.
  void keepMovedLines(const QString &filePath);
  // Edits were thrown away: breakpoints go back to their lines in the file.
  void restoreMovedLines(const QString &filePath);

  // Follows a renamed or moved file or folder.
  void retargetPaths(const QString &oldPath, const QString &newPath);

  void clearAll();

  void clearFile(const QString &filePath);

  Breakpoint breakpoint(int id) const;

  QList<Breakpoint> breakpointsForFile(const QString &filePath) const;

  QList<Breakpoint> allBreakpoints() const;

  bool hasBreakpoint(const QString &filePath, int line) const;

  Breakpoint breakpointAt(const QString &filePath, int line) const;

  void setEnabled(int id, bool enabled);

  void setCondition(int id, const QString &condition);

  void setHitCondition(int id, const QString &hitCondition);

  void setLogMessage(int id, const QString &message);

  void setDapClient(DapClient *client);
  DapClient *dapClient() const { return m_dapClient; }

  void syncAllBreakpoints();

  void syncFileBreakpoints(const QString &filePath);

  void updateVerification(const QString &filePath,
                          const QList<DapBreakpoint> &verified);

  void resetVerification();

  int addFunctionBreakpoint(const QString &functionName);

  void removeFunctionBreakpoint(int id);

  void setFunctionBreakpointEnabled(int id, bool enabled);

  QList<FunctionBreakpoint> allFunctionBreakpoints() const;

  void syncFunctionBreakpoints();

  int addDataBreakpoint(const QString &dataId,
                        const QString &accessType = "write",
                        const QString &description = QString());

  void setDataBreakpointEnabled(int id, bool enabled);

  void clearDataBreakpoints();

  void removeDataBreakpoint(int id);

  QList<DataBreakpoint> allDataBreakpoints() const;

  void syncDataBreakpoints();

  void setExceptionBreakpoints(const QStringList &filterIds);

  QStringList enabledExceptionFilters() const;

  QJsonObject saveToJson() const;

  void loadFromJson(const QJsonObject &json);

  bool saveToFile(const QString &filePath);

  bool loadFromFile(const QString &filePath);

  void setWorkspaceFolder(const QString &folder);

  bool loadFromLightpadDir();

  bool saveToLightpadDir();

  QString lightpadBreakpointsPath() const;

signals:

  void breakpointAdded(const Breakpoint &bp);

  void breakpointRemoved(int id, const QString &filePath, int line);

  void breakpointChanged(const Breakpoint &bp);

  void fileBreakpointsChanged(const QString &filePath);
  // Lines or paths changed without a breakpoint being added or removed.
  void breakpointsMoved(const QString &filePath);

  void allBreakpointsCleared();

  void dataBreakpointsChanged();

  void functionBreakpointsChanged();

  void exceptionBreakpointsChanged();

private:
  BreakpointManager();
  ~BreakpointManager() = default;
  BreakpointManager(const BreakpointManager &) = delete;
  BreakpointManager &operator=(const BreakpointManager &) = delete;

  bool canSync() const;
  void fileChanged(const QString &filePath);
  DapSourceBreakpoint toSourceBreakpoint(const Breakpoint &bp) const;
  void applyVerification(Breakpoint &bp, const DapBreakpoint &dapBp);

  int m_nextId;
  QMap<int, Breakpoint> m_breakpoints;
  QMap<QString, QList<int>> m_fileBreakpoints;
  // Per file with unsaved edits, the line of each breakpoint before them.
  QHash<QString, QHash<int, int>> m_savedLines;

  QMap<int, FunctionBreakpoint> m_functionBreakpoints;
  int m_nextFunctionBpId;

  QMap<int, DataBreakpoint> m_dataBreakpoints;
  QHash<DapClient *, QMap<int, DataBreakpoint>> m_sessionDataBreakpoints;
  int m_nextDataBpId;

  QStringList m_enabledExceptionFilters;

  QPointer<DapClient> m_dapClient;
  QMap<QString, QList<QList<int>>> m_pendingBreakpointSyncs;
  QHash<int, int> m_dapBreakpointIds;
  QString m_workspaceFolder;
};

#endif
