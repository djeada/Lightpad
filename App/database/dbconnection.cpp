#include "dbconnection.h"

#include "clisession.h"
#include "dbprojectdiscovery.h"
#include "sqlitesession.h"
#include "sqlstatementsplitter.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <atomic>

namespace {
std::atomic<quint64> g_nextRequestId{1};
}

DbConnection::DbConnection(const DbConnectionProfile &profile, QObject *parent)
    : QObject(parent), m_profile(profile) {}

DbConnection::~DbConnection() { destroySession(false); }

void DbConnection::createSession() {
  destroySession();
  if (m_profile.engine == DbEngine::Sqlite) {
    m_session = std::make_unique<SqliteSession>(m_profile);
  } else {
    m_session = std::make_unique<CliSession>(m_profile);
  }
  m_session->setMaxRows(m_maxRows);
  connect(m_session.get(), &IDbSession::opened, this, &DbConnection::onOpened);
  connect(m_session.get(), &IDbSession::openFailed, this,
          &DbConnection::onOpenFailed);
  connect(m_session.get(), &IDbSession::closed, this, &DbConnection::onClosed);
  connect(m_session.get(), &IDbSession::statementFinished, this,
          &DbConnection::onStatementFinished);
  connect(m_session.get(), &IDbSession::requestFinished, this,
          &DbConnection::onRequestFinished);
}

void DbConnection::destroySession(bool later) {
  if (!m_session) {
    return;
  }
  m_session->disconnect(this);
  if (later) {
    m_session.release()->deleteLater();
  } else {
    m_session.reset();
  }
}

void DbConnection::setMaxRows(int rows) {
  m_maxRows = rows;
  if (m_session) {
    m_session->setMaxRows(rows);
  }
}

void DbConnection::setProfile(const DbConnectionProfile &profile) {
  const bool targetChanged = !profile.sameTargetAs(m_profile);
  const bool databaseChanged = profile.database != m_profile.database;
  const QString activeDatabase = m_profile.database;
  m_profile = profile;
  if (m_state == DbConnectionState::Disconnected) {
    return;
  }
  if (targetChanged) {
    disconnectFromServer();
    m_hasPassword = false;
    m_password.clear();
  } else if (databaseChanged) {
    // The open session still uses the old database until it switches; keep
    // reporting that one so the panel never shows a database it is not in.
    m_profile.database = activeDatabase;
    if (profile.database.isEmpty()) {
      return;
    }
    if (DbCatalog::useDatabaseStatement(profile.engine, profile.database)
            .isEmpty()) {
      // psql cannot switch databases inside a session: reconnect instead.
      m_profile.database = profile.database;
      const QString password = m_password;
      const bool hadPassword = m_hasPassword;
      disconnectFromServer();
      if (hadPassword || !profile.needsPassword()) {
        connectToServer(password);
      }
    } else {
      switchDatabase(profile.database);
    }
  }
}

void DbConnection::setState(DbConnectionState state, const QString &error) {
  m_state = state;
  m_lastError = error;
  emit stateChanged(state);
}

void DbConnection::connectToServer(const QString &password) {
  if (m_state == DbConnectionState::Connecting ||
      m_state == DbConnectionState::Connected) {
    return;
  }
  m_password = password;
  m_hasPassword = true;
  m_schema = DbSchema();
  m_schemaError.clear();
  m_databases.clear();
  m_statistics = {};
  m_statisticsError.clear();
  m_sqliteFiles.clear();
  m_sqliteSchemas.clear();
  setState(DbConnectionState::Connecting);
  createSession();
  m_session->open(password);
}

bool DbConnection::reconnect() {
  if (m_state == DbConnectionState::Connecting) {
    return true;
  }
  if (!m_hasPassword && !resolvePassword()) {
    return false;
  }
  if (m_state == DbConnectionState::Connected) {
    return true;
  }
  connectToServer(m_password);
  return true;
}

bool DbConnection::resolvePassword() {
  switch (m_profile.passwordSource) {
  case DbPasswordSource::None:
    rememberPassword(QString());
    return true;
  case DbPasswordSource::Environment: {
    bool found = false;
    const QString value =
        DbProjectDiscovery::environmentValue(m_profile.passwordEnv, &found);
    if (found) {
      rememberPassword(value);
    }
    return found;
  }
  case DbPasswordSource::Ask:
    break;
  }
  return m_profile.engine == DbEngine::Sqlite;
}

void DbConnection::disconnectFromServer() {
  failPendingRequests(QStringLiteral("The connection was closed."));
  if (m_session) {
    m_session->disconnect(this);
    m_session->close();
    destroySession();
  }
  m_hasActive = false;
  m_userRequestActive = false;
  m_schema = DbSchema();
  m_schemaError.clear();
  m_databases.clear();
  m_schemaLoading = false;
  m_statisticsLoading = false;
  m_statistics = {};
  emit statisticsChanged();
  setState(DbConnectionState::Disconnected);
}

void DbConnection::onOpened() {
  setState(DbConnectionState::Connected);
  if (m_profile.engine != DbEngine::Sqlite) {
    Request dbs;
    dbs.id = g_nextRequestId++;
    dbs.purpose = Purpose::Databases;
    dbs.statements = {DbCatalog::databaseListQuery(m_profile.engine)};
    enqueue(dbs);
  }
  refreshSchema();
  pump();
}

void DbConnection::onOpenFailed(const QString &message) {
  destroySession();

  if (m_profile.needsPassword()) {
    // A rejected password must be asked for (or re-read) again.
    m_password.clear();
    m_hasPassword = false;
  }
  failPendingRequests(message);
  setState(DbConnectionState::Failed,
           message.isEmpty() ? QStringLiteral("Could not connect.") : message);
}

void DbConnection::onClosed(const QString &reason) {

  if (m_state == DbConnectionState::Disconnected) {
    return;
  }
  const bool wasConnected = m_state == DbConnectionState::Connected;
  failPendingRequests(
      reason.isEmpty() ? QStringLiteral("The connection was closed.") : reason);
  m_hasActive = false;
  m_userRequestActive = false;
  if (wasConnected) {
    setState(DbConnectionState::Disconnected, reason);
  }
}

void DbConnection::failPendingRequests(const QString &message) {
  QQueue<Request> pending;
  pending.swap(m_queue);
  if (m_hasActive) {
    // Nobody else will report the request that was running.
    pending.prepend(m_active);
    m_hasActive = false;
    m_userRequestActive = false;
  }
  for (const Request &r : pending) {
    if (r.purpose != Purpose::User) {
      continue;
    }
    DbStatementResult res;
    res.ok = false;
    res.error = message;
    if (!r.statements.isEmpty()) {
      res.sql = r.statements.first();
    }
    emit statementFinished(r.id, 0, res);
    emit requestFinished(r.id, false);
  }
  m_schemaLoading = false;
  m_statisticsLoading = false;
}

quint64 DbConnection::execute(const QStringList &statements, bool stopOnError) {
  Request r;
  r.id = g_nextRequestId++;
  r.purpose = Purpose::User;
  r.statements = statements;
  r.stopOnError = stopOnError;

  if (m_profile.readOnly) {
    for (int i = 0; i < statements.size(); ++i) {
      const SqlStatementKind kind =
          SqlStatementSplitter::classify(statements[i], m_profile.engine);
      if (!SqlStatementSplitter::isReadOnly(kind)) {
        DbStatementResult res;
        res.sql = statements[i];
        res.ok = false;
        res.error =
            QStringLiteral("\"%1\" is a read-only connection; this statement "
                           "would modify data. Turn off \"Read-only\" in the "
                           "connection settings to run it.")
                .arg(m_profile.name);
        emit requestStarted(r.id);
        emit statementFinished(r.id, i, res);
        emit requestFinished(r.id, false);
        return r.id;
      }
    }
  }

  if (m_state != DbConnectionState::Connected) {
    if (m_state == DbConnectionState::Connecting || reconnect()) {
      emit requestStarted(r.id);
      enqueue(r);
      return r.id;
    }
    DbStatementResult res;
    res.ok = false;
    res.error = QStringLiteral("Not connected to \"%1\".").arg(m_profile.name);
    if (!statements.isEmpty()) {
      res.sql = statements.first();
    }
    emit requestStarted(r.id);
    emit statementFinished(r.id, 0, res);
    emit requestFinished(r.id, false);
    return r.id;
  }
  emit requestStarted(r.id);
  enqueue(r);
  return r.id;
}

void DbConnection::enqueue(const Request &request) {
  m_queue.enqueue(request);
  pump();
}

void DbConnection::pump() {
  if (m_hasActive || m_state != DbConnectionState::Connected || !m_session ||
      m_queue.isEmpty()) {
    return;
  }
  m_active = m_queue.dequeue();
  m_hasActive = true;
  m_userRequestActive = m_active.purpose == Purpose::User;
  m_metaRows = DbResultSet();
  m_metaFailed = false;
  if (m_active.purpose == Purpose::Schema) {
    m_schemaLoading = true;
  }
  m_session->setMaxRows(m_active.purpose == Purpose::User ? m_maxRows : 0);
  m_session->execute(m_active.id, m_active.statements, m_active.stopOnError);
}

void DbConnection::onStatementFinished(quint64 id, int index,
                                       const DbStatementResult &r) {
  if (!m_hasActive || id != m_active.id) {
    return;
  }
  if (m_active.purpose == Purpose::User) {
    if (r.ok) {
      const SqlStatementKind kind =
          SqlStatementSplitter::classify(r.sql, m_profile.engine);
      static const QRegularExpression attachment(
          QStringLiteral("^\\s*(ATTACH|DETACH)\\b"),
          QRegularExpression::CaseInsensitiveOption);
      if (kind == SqlStatementKind::Ddl ||
          attachment.match(SqlStatementSplitter::stripComments(r.sql))
              .hasMatch()) {
        m_schemaDirty = true;
      }
      if (kind == SqlStatementKind::Dml || kind == SqlStatementKind::Ddl)
        m_statisticsDirty = true;
    }
    emit statementFinished(id, index, r);
    return;
  }
  if (m_active.purpose == Purpose::Statistics) {
    if (r.ok) {
      for (const auto &rows : r.resultSets)
        DbStatisticsQueries::merge(m_pendingStatistics, rows);
    } else if (!m_statisticsErrors.contains(r.error))
      m_statisticsErrors << r.error;
    return;
  }
  if (!r.ok) {
    m_metaFailed = true;
    if (m_active.purpose == Purpose::Schema ||
        m_active.purpose == Purpose::SchemaDatabases) {
      m_schemaError = r.error;
      emit schemaError(r.error);
    }
  } else if (!r.resultSets.isEmpty()) {
    m_metaRows = r.resultSets.first();
  }
}

void DbConnection::onRequestFinished(quint64 id, bool cancelled) {
  if (!m_hasActive || id != m_active.id) {
    return;
  }
  const Request done = m_active;
  m_hasActive = false;
  m_userRequestActive = false;

  switch (done.purpose) {
  case Purpose::User:
    emit requestFinished(id, cancelled);
    if (m_schemaDirty) {

      m_schemaDirty = false;
      refreshSchema();
    } else if (m_statisticsDirty) {
      m_statisticsDirty = false;
      refreshStatistics();
    }
    break;
  case Purpose::Schema:
    m_schemaLoading = false;
    if (!m_metaFailed) {
      m_schemaError.clear();
      m_schema = DbCatalog::buildSchema(m_metaRows);
    }
    emit schemaLoaded();
    if (!m_metaFailed && !cancelled) {
      m_statisticsDirty = false;
      refreshStatistics();
    }
    break;
  case Purpose::SchemaDatabases:
    if (!m_metaFailed && !cancelled) {
      QStringList schemas = DbCatalog::parseDatabaseList(m_metaRows);
      if (!schemas.contains(QStringLiteral("temp")))
        schemas << QStringLiteral("temp");
      m_sqliteSchemas = schemas;
      m_sqliteFiles.clear();
      for (const auto &row : m_metaRows.rows)
        if (row.size() >= 2)
          m_sqliteFiles[row[0].toString()] = row[1].toString();
      Request schema;
      schema.id = g_nextRequestId++;
      schema.purpose = Purpose::Schema;
      schema.statements = {DbCatalog::sqliteSchemaQuery(schemas)};
      enqueue(schema);
    } else {
      m_schemaLoading = false;
      emit schemaLoaded();
    }
    break;
  case Purpose::Databases:
    if (!m_metaFailed) {
      m_databases = DbCatalog::parseDatabaseList(m_metaRows);
    }
    emit databasesLoaded();
    break;
  case Purpose::UseDatabase:
    if (!m_metaFailed) {
      m_profile.database = done.argument;
      m_statistics = {};
      emit statisticsChanged();
      emit databaseChanged(done.argument);
      refreshSchema();
    }
    break;
  case Purpose::Statistics:
    m_statisticsLoading = false;
    if (!cancelled) {
      m_pendingStatistics.updatedAt = QDateTime::currentDateTime();
      for (auto it = m_pendingStatistics.databases.begin();
           it != m_pendingStatistics.databases.end(); ++it) {
        const QString file = m_sqliteFiles.value(it.key());
        if (!file.isEmpty())
          it->walBytes = QFileInfo(file + "-wal").exists()
                             ? QFileInfo(file + "-wal").size()
                             : 0;
      }
      m_statistics = m_pendingStatistics;
    }
    m_statisticsError = cancelled ? tr("Storage refresh cancelled")
                                  : m_statisticsErrors.join('\n');
    emit statisticsChanged();
    break;
  }
  pump();
}

void DbConnection::cancel() {
  if (m_session && m_hasActive) {
    m_session->cancel();
  }

  QQueue<Request> keep;
  while (!m_queue.isEmpty()) {
    const Request r = m_queue.dequeue();
    if (r.purpose == Purpose::User) {
      emit requestFinished(r.id, true);
    } else {
      keep.enqueue(r);
    }
  }
  m_queue = keep;
}

void DbConnection::refreshSchema() {
  if (m_state != DbConnectionState::Connected) {
    return;
  }
  Request r;
  r.id = g_nextRequestId++;
  r.purpose = m_profile.engine == DbEngine::Sqlite ? Purpose::SchemaDatabases
                                                   : Purpose::Schema;
  r.statements = {
      m_profile.engine == DbEngine::Sqlite
          ? QStringLiteral(
                "SELECT name, file FROM pragma_database_list ORDER BY seq")
          : DbCatalog::schemaQuery(m_profile.engine)};
  m_schemaLoading = true;
  enqueue(r);
}

void DbConnection::refreshStatistics(bool includeLargeTables) {
  if (!isConnected() || m_statisticsLoading)
    return;
  m_pendingStatistics = {};
  m_statisticsErrors.clear();
  m_statisticsError.clear();
  QStringList schemas = m_sqliteSchemas;
  if (schemas.isEmpty())
    schemas << "main";
  bool defer = false;
  if (m_profile.engine == DbEngine::Sqlite && !includeLargeTables) {
    constexpr qint64 automaticLimit = 128 * 1024 * 1024;
    for (const QString &file : m_sqliteFiles)
      if (QFileInfo(file).size() + QFileInfo(file + "-wal").size() >
          automaticLimit)
        defer = true;
  }
  m_pendingStatistics.tableSizesDeferred = defer;
  Request request;
  request.id = g_nextRequestId++;
  request.purpose = Purpose::Statistics;
  request.stopOnError = false;
  request.statements =
      DbStatisticsQueries::databaseQueries(m_profile.engine, schemas);
  if (!defer)
    request.statements << DbStatisticsQueries::tableQueries(m_profile.engine,
                                                            schemas);
  m_statisticsLoading = true;
  emit statisticsChanged();
  enqueue(request);
}

void DbConnection::cancelStatistics() {
  QQueue<Request> keep;
  while (!m_queue.isEmpty()) {
    const auto request = m_queue.dequeue();
    if (request.purpose != Purpose::Statistics)
      keep.enqueue(request);
  }
  m_queue = keep;
  if (m_hasActive && m_active.purpose == Purpose::Statistics)
    m_session->cancel();
  else if (m_statisticsLoading) {
    m_statisticsLoading = false;
    m_statisticsError = tr("Storage refresh cancelled");
    emit statisticsChanged();
  }
}

void DbConnection::setExactRowCount(const QString &schema, const QString &table,
                                    qint64 rows) {
  if (rows < 0)
    return;
  auto &info = m_statistics.tables[{schema, table}];
  info.schema = schema;
  info.table = table;
  info.rows = rows;
  info.rowsEstimated = false;
  emit statisticsChanged();
}

void DbConnection::switchDatabase(const QString &database) {
  const QString sql =
      DbCatalog::useDatabaseStatement(m_profile.engine, database);
  if (sql.isEmpty() || m_state != DbConnectionState::Connected) {
    return;
  }
  Request r;
  r.id = g_nextRequestId++;
  r.purpose = Purpose::UseDatabase;
  r.statements = {sql};
  r.argument = database;
  enqueue(r);
}
