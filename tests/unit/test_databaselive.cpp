#include "database/dbcatalog.h"
#include "database/dbconnection.h"
#include "database/sqlstatementsplitter.h"

#include <QEventLoop>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

namespace {

struct RunOutcome {
  QVector<DbStatementResult> results;
  bool cancelled = false;
  bool finished = false;
};

RunOutcome run(DbConnection &conn, const QStringList &sql, bool stop = true) {

  RunOutcome out;
  QEventLoop loop;
  QObject::connect(&conn, &DbConnection::statementFinished, &loop,
                   [&](quint64, int index, const DbStatementResult &r) {
                     if (out.results.size() <= index) {
                       out.results.resize(index + 1);
                     }
                     out.results[index] = r;
                   });
  QObject::connect(&conn, &DbConnection::requestFinished, &loop,
                   [&](quint64, bool cancelled) {
                     out.cancelled = cancelled;
                     out.finished = true;
                     loop.quit();
                   });
  QTimer timeout;
  timeout.setSingleShot(true);
  QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  timeout.start(30000);
  conn.execute(sql, stop);
  if (!out.finished) {
    loop.exec();
  }
  return out;
}

bool connectAndWait(DbConnection &conn, const QString &password,
                    QString *error = nullptr, int timeoutMs = 60000) {
  QEventLoop loop;
  QTimer timeout;
  timeout.setSingleShot(true);
  QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  QObject::connect(&conn, &DbConnection::stateChanged, &loop,
                   [&](DbConnectionState s) {
                     if (s == DbConnectionState::Connected ||
                         s == DbConnectionState::Failed) {
                       loop.quit();
                     }
                   });
  timeout.start(timeoutMs);
  conn.connectToServer(password);
  if (conn.state() == DbConnectionState::Connecting) {
    loop.exec();
  }
  if (error) {
    *error = conn.lastError();
  }
  return conn.isConnected();
}

bool waitForTable(DbConnection &conn, const QString &table, int seconds = 20) {
  for (int i = 0; i < seconds * 10 && !conn.schema().findByName(table); ++i) {
    QSignalSpy spy(&conn, &DbConnection::schemaLoaded);
    spy.wait(100);
  }
  return conn.schema().findByName(table) != nullptr;
}

struct EnvTarget {
  QString container;
  QString user;
  QString password;
  bool valid = false;
};

EnvTarget targetFromEnv(const char *var) {
  EnvTarget t;
  const QString v = QString::fromLocal8Bit(qgetenv(var));
  const QStringList parts = v.split(':');
  if (parts.size() >= 4 && parts[0] == "docker") {
    t.container = parts[1];
    t.user = parts[2];
    t.password = parts.mid(3).join(':');
    t.valid = true;
  }
  return t;
}

QVariant cell(const DbStatementResult &r, int row, int col) {
  return r.resultSets.value(0).rows.value(row).value(col);
}

} // namespace

class TestDatabaseLive : public QObject {
  Q_OBJECT

private slots:
  void sqliteFullWorkflow();
  void sqliteErrorsDoNotStopWhenAsked();
  void sqliteReadOnlyProfileRefusesWrites();
  void sqliteMissingFileFailsToOpen();
  void sqliteRowLimit();
  void sqliteLimitStopsUnboundedResults();
  void sqliteCancellationInterruptsBatch();
  void sqliteCompleteSchemaAndStructure();
  void sqliteLargeSchemaIsComplete();
  void sqliteBlobValuesArePreserved();
  void sqliteLimitedReturningStillWritesAllRows();
  void sqliteSchemaAndDisconnect();
  void sqliteDisconnectInsideResultHandler();
  void sqliteStorageIncludesIndexesAttachedAndTemporaryTables();
  void sqliteLargeDatabaseDefersTableSizes();
  void sqliteStorageCancellationPreservesUserQuery();

  void missingClientProgramGivesAHelpfulError();
  void sqlServerWorkflow();
  void postgresWorkflow();
  void mysqlWorkflow();

private:
  void engineWorkflow(DbEngine engine, const EnvTarget &target,
                      const QString &database, const QString &tableSuffix);
  QTemporaryDir m_dir;
};

static DbConnectionProfile sqliteProfile(const QString &path,
                                         bool readOnly = false) {
  DbConnectionProfile p;
  p.id = "sqlite-test";
  p.name = "sqlite test";
  p.engine = DbEngine::Sqlite;
  p.filePath = path;
  p.readOnly = readOnly;
  return p;
}

static QString makeSqliteFile(QTemporaryDir &dir, const QString &name) {
  const QString path = dir.filePath(name);
  QFile f(path);
  f.open(QIODevice::WriteOnly);
  f.close();
  return path;
}

void TestDatabaseLive::sqliteFullWorkflow() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "a.db")));
  QString err;
  QVERIFY2(connectAndWait(conn, "", &err), qPrintable(err));

  auto out = run(conn, {"CREATE TABLE people (id INTEGER PRIMARY KEY, name "
                        "TEXT NOT NULL, age INT)",
                        "INSERT INTO people (name, age) VALUES ('Ann', 30), "
                        "('Bob', NULL), ('Cy', 41)",
                        "SELECT id, name, age FROM people ORDER BY id"});
  QVERIFY(out.finished);
  QCOMPARE(out.results.size(), 3);
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  QVERIFY(!out.results[0].hasRows());
  QCOMPARE(out.results[1].rowsAffected, qint64(3));
  QVERIFY(out.results[2].ok);
  QCOMPARE(out.results[2].resultSets[0].rows.size(), 3);
  QCOMPARE(cell(out.results[2], 0, 1).toString(), QString("Ann"));
  QCOMPARE(cell(out.results[2], 0, 2).toInt(), 30);
  QVERIFY(cell(out.results[2], 1, 2).isNull());
  QCOMPARE(out.results[2].resultSets[0].columns[1].name, QString("name"));
  QVERIFY(out.results[2].elapsedMs >= 0);

  QVERIFY(waitForTable(conn, "people"));
  const DbTableInfo *t = conn.schema().findByName("people");
  QVERIFY(t);
  QCOMPARE(t->columns.size(), 3);
  QVERIFY(t->columns[0].primaryKey);
  QVERIFY(!t->columns[1].nullable);
  QCOMPARE(t->columns[1].type, QString("TEXT"));
}

void TestDatabaseLive::sqliteErrorsDoNotStopWhenAsked() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "b.db")));
  QVERIFY(connectAndWait(conn, ""));
  auto out = run(conn, {"SELECT * FROM missing", "SELECT 1 AS one"}, true);
  QCOMPARE(out.results.size(), 1);
  QVERIFY(!out.results[0].ok);
  QVERIFY(out.results[0].error.contains("missing"));
  out = run(conn, {"SELECT * FROM missing", "SELECT 1 AS one"}, false);
  QCOMPARE(out.results.size(), 2);
  QVERIFY(!out.results[0].ok);
  QVERIFY(out.results[1].ok);
  QCOMPARE(cell(out.results[1], 0, 0).toInt(), 1);
}

void TestDatabaseLive::sqliteReadOnlyProfileRefusesWrites() {
  const QString path = makeSqliteFile(m_dir, "ro.db");
  {
    DbConnection setup(sqliteProfile(path));
    QVERIFY(connectAndWait(setup, ""));
    run(setup, {"CREATE TABLE t (a INT)", "INSERT INTO t VALUES (1)"});
  }
  DbConnection conn(sqliteProfile(path, true));
  QVERIFY(connectAndWait(conn, ""));
  auto out = run(conn, {"DELETE FROM t"});
  QCOMPARE(out.results.size(), 1);
  QVERIFY(!out.results[0].ok);
  QVERIFY(out.results[0].error.contains("read-only"));
  out = run(conn, {"SELECT COUNT(*) FROM t"});
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 1);
}

void TestDatabaseLive::sqliteMissingFileFailsToOpen() {
  DbConnection conn(sqliteProfile(m_dir.filePath("does-not-exist.db")));
  QString err;
  QVERIFY(!connectAndWait(conn, "", &err));
  QCOMPARE(conn.state(), DbConnectionState::Failed);
  QVERIFY(err.contains("does not exist"));

  const QString junk = m_dir.filePath("junk.db");
  QFile f(junk);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write("this is definitely not a sqlite database file, just text........");
  f.close();
  DbConnection bad(sqliteProfile(junk));
  QVERIFY(!connectAndWait(bad, "", &err));
  QVERIFY(!err.isEmpty());
}

void TestDatabaseLive::sqliteRowLimit() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "big.db")));
  conn.setMaxRows(50);
  QVERIFY(connectAndWait(conn, ""));
  auto out = run(conn, {"WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 "
                        "FROM n WHERE x < 500) SELECT x FROM n"});
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  const auto &rs = out.results[0].resultSets[0];
  QCOMPARE(rs.rows.size(), 50);
  QCOMPARE(rs.totalRows, qint64(51));
  QVERIFY(!rs.totalRowsKnown);
  QVERIFY(rs.truncated);
}

void TestDatabaseLive::sqliteLimitStopsUnboundedResults() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "unbounded.db")));
  conn.setMaxRows(10);
  QVERIFY(connectAndWait(conn, ""));
  QTimer::singleShot(3000, &conn, &DbConnection::cancel);
  auto out = run(conn, {"WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 "
                        "FROM n) SELECT x FROM n"});
  QVERIFY(out.finished);
  QVERIFY(!out.cancelled);
  QCOMPARE(out.results[0].resultSets[0].rows.size(), 10);
  QVERIFY(out.results[0].resultSets[0].truncated);
}

void TestDatabaseLive::sqliteCancellationInterruptsBatch() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "cancel.db")));
  QVERIFY(connectAndWait(conn, ""));
  QTimer::singleShot(30, &conn, &DbConnection::cancel);
  QElapsedTimer timer;
  timer.start();
  auto out = run(conn,
                 {"WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM "
                  "n WHERE x<1000000000) SELECT sum(x) FROM n",
                  "CREATE TABLE must_not_run (id INT)"},
                 false);
  QVERIFY(out.finished);
  QVERIFY(out.cancelled);
  QVERIFY(timer.elapsed() < 3000);
  auto next =
      run(conn, {"SELECT count(*) FROM sqlite_master WHERE name='must_not_run'",
                 "SELECT 42"});
  QVERIFY(next.finished);
  QCOMPARE(cell(next.results[0], 0, 0).toInt(), 0);
  QCOMPARE(cell(next.results[1], 0, 0).toInt(), 42);
}

void TestDatabaseLive::sqliteCompleteSchemaAndStructure() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "structure.db")));
  QVERIFY(connectAndWait(conn, ""));
  auto out = run(
      conn,
      {"CREATE TABLE people (id INTEGER PRIMARY KEY, name TEXT "
       "DEFAULT 'guest', upper_name TEXT GENERATED ALWAYS AS "
       "(upper(name)) STORED, ref INTEGER REFERENCES people(id))",
       "CREATE UNIQUE INDEX people_name ON people(name)",
       "CREATE TRIGGER people_trigger AFTER INSERT ON people BEGIN "
       "SELECT 1; END",
       "CREATE TABLE sqliteLegitimateName (id INT)",
       "CREATE TABLE composite_key (a INTEGER, b INTEGER, PRIMARY KEY(a, b))",
       "ATTACH DATABASE ':memory:' AS extra",
       "CREATE TABLE extra.people (other TEXT)",
       "CREATE TEMP TABLE people (temporary_field INT)"});
  QVERIFY(out.finished);
  for (const auto &result : out.results)
    QVERIFY2(result.ok, qPrintable(result.error));
  QVERIFY(waitForTable(conn, "sqliteLegitimateName"));
  QTRY_VERIFY(conn.schema().find("extra", "people"));
  QTRY_VERIFY(conn.schema().find("temp", "people"));
  const auto *table = conn.schema().find("main", "people");
  QVERIFY(table);
  QCOMPARE(table->columns.size(), 4);
  QVERIFY(conn.schema().find("main", "composite_key")->columns[0].nullable);
  QVERIFY(!table->columns[0].nullable);
  QCOMPARE(table->columns[1].defaultValue, QString("'guest'"));
  QCOMPARE(table->columns[2].hidden, 3);
  QVERIFY(table->createSql.contains("GENERATED ALWAYS"));
  auto details = run(conn, DbCatalog::sqliteTableDetailsQueries(*table));
  QCOMPARE(details.results.size(), 5);
  for (const auto &result : details.results)
    QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(details.results[0].resultSets[0].rows.size(), 4);
  QCOMPARE(details.results[1].resultSets[0].rows.size(), 1);
  QCOMPARE(details.results[2].resultSets[0].rows.size(), 1);
  QCOMPARE(details.results[3].resultSets[0].rows.size(), 1);
  QCOMPARE(details.results[4].resultSets[0].rows.size(), 3);
  auto qualified =
      run(conn, {DbCatalog::selectTopSql(DbEngine::Sqlite, *table, 1)});
  QCOMPARE(qualified.results[0].resultSets[0].columns[0].name, QString("id"));
}

void TestDatabaseLive::sqliteLargeSchemaIsComplete() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "large_schema.db")));
  QVERIFY(connectAndWait(conn, ""));
  QStringList columns;
  for (int c = 0; c < 100; ++c)
    columns << QString("c%1 INTEGER").arg(c);
  QStringList statements = {"BEGIN"};
  for (int t = 0; t < 101; ++t)
    statements
        << QString("CREATE TABLE t%1 (%2)").arg(t).arg(columns.join(','));
  statements << "COMMIT";
  auto out = run(conn, statements);
  QVERIFY(out.finished);
  QTRY_COMPARE(conn.schema().columnCount(), 10100);
  QCOMPARE(conn.schema().tables.size(), 101);
}

void TestDatabaseLive::sqliteBlobValuesArePreserved() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "blobs.db")));
  QVERIFY(connectAndWait(conn, ""));
  auto out = run(conn, {"SELECT X'000102ff', X'', NULL, 9223372036854775807"});
  const auto &rows = out.results[0];
  QCOMPARE(cell(rows, 0, 0).typeId(), int(QMetaType::QByteArray));
  QCOMPARE(cell(rows, 0, 0).toByteArray(), QByteArray::fromHex("000102ff"));
  QCOMPARE(cell(rows, 0, 1).typeId(), int(QMetaType::QByteArray));
  QVERIFY(!cell(rows, 0, 1).isNull());
  QVERIFY(cell(rows, 0, 2).isNull());
  QCOMPARE(cell(rows, 0, 3).toLongLong(), Q_INT64_C(9223372036854775807));
  DbTableInfo table;
  table.schema = "main";
  table.name = "blobs";
  table.columns = {{"payload", "BLOB"}};
  auto filtered = run(
      conn,
      {"CREATE TABLE blobs (payload BLOB)",
       "INSERT INTO blobs VALUES (X'000102ff'), (X'abcd')",
       DbCatalog::tablePageSql(DbEngine::Sqlite, table, 25, 0, "0x000102ff")});
  QVERIFY(filtered.results[2].ok);
  QCOMPARE(filtered.results[2].resultSets[0].rows.size(), 1);
}

void TestDatabaseLive::sqliteLimitedReturningStillWritesAllRows() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "returning.db")));
  conn.setMaxRows(3);
  QVERIFY(connectAndWait(conn, ""));
  auto out =
      run(conn, {"CREATE TABLE t (id INTEGER PRIMARY KEY)",
                 "WITH RECURSIVE n(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM n "
                 "WHERE x<20) INSERT INTO t SELECT x FROM n RETURNING id",
                 "SELECT count(*) FROM t"});
  QVERIFY(out.finished);
  QCOMPARE(out.results.size(), 3);
  for (const auto &result : out.results)
    QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(out.results[1].resultSets[0].rows.size(), 3);
  QVERIFY(out.results[1].resultSets[0].truncated);
  QCOMPARE(cell(out.results[2], 0, 0).toInt(), 20);
}

void TestDatabaseLive::sqliteSchemaAndDisconnect() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "c.db")));
  QVERIFY(connectAndWait(conn, ""));
  run(conn, {"CREATE TABLE a (x INT)", "CREATE VIEW v AS SELECT x FROM a"});
  QVERIFY(waitForTable(conn, "v"));
  QVERIFY(conn.schema().findByName("v"));
  QVERIFY(conn.schema().findByName("v")->isView);
  QVERIFY(!conn.schema().findByName("a")->isView);
  conn.disconnectFromServer();
  QCOMPARE(conn.state(), DbConnectionState::Disconnected);
  QVERIFY(conn.schema().isEmpty());

  auto out = run(conn, {"SELECT 7 AS n"});
  QVERIFY(out.finished);
  QVERIFY(out.results[0].ok);
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 7);
}

static void disconnectInsideHandler(DbConnection &conn, const QString &sql) {
  QEventLoop loop;
  bool done = false;
  auto c = QObject::connect(&conn, &DbConnection::statementFinished, &conn,
                            [&](quint64, int, const DbStatementResult &) {
                              conn.disconnectFromServer();
                              done = true;
                              loop.quit();
                            });
  conn.execute({sql});
  QTimer::singleShot(15000, &loop, &QEventLoop::quit);
  if (!done) {
    loop.exec();
  }
  QObject::disconnect(c);
  QVERIFY(done);
  QTest::qWait(300);
  QCOMPARE(conn.state(), DbConnectionState::Disconnected);
}

void TestDatabaseLive::sqliteDisconnectInsideResultHandler() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "d.db")));
  QVERIFY(connectAndWait(conn, ""));
  disconnectInsideHandler(conn, "SELECT 1");

  auto out = run(conn, {"SELECT 2 AS two"});
  QVERIFY(out.results.value(0).ok);
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 2);
}

void TestDatabaseLive::
    sqliteStorageIncludesIndexesAttachedAndTemporaryTables() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "storage.db")));
  QVERIFY(connectAndWait(conn, ""));
  conn.setMaxRows(1);
  const auto out =
      run(conn, {"CREATE TABLE things(id INTEGER PRIMARY KEY, name TEXT "
                 "UNIQUE, payload BLOB)",
                 "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n "
                 "WHERE i<50) INSERT INTO things(name,payload) SELECT 'item "
                 "'||i, randomblob(8192) FROM n",
                 "CREATE INDEX things_payload ON things(payload)",
                 "CREATE VIEW things_view AS SELECT name FROM things",
                 "ATTACH ':memory:' AS \"other db\"",
                 "CREATE TABLE \"other db\".things(id INTEGER)",
                 "CREATE TEMP TABLE scratch(n TEXT)"});
  QVERIFY(out.finished);
  for (const auto &r : out.results)
    QVERIFY2(r.ok, qPrintable(r.error));
  QTRY_VERIFY_WITH_TIMEOUT(!conn.schemaLoading() && !conn.statisticsLoading(),
                           15000);
  QVERIFY2(conn.lastStatisticsError().isEmpty(),
           qPrintable(conn.lastStatisticsError()));
  const auto &stats = conn.statistics();
  QVERIFY(stats.updatedAt.isValid());
  QVERIFY(stats.databases.contains("main"));
  QVERIFY(stats.databases.contains("other db"));
  QVERIFY(stats.databases.contains("temp"));
  QCOMPARE(stats.databases.value("main").totalBytes,
           QFileInfo(conn.profile().filePath).size());
  const auto *table = stats.table("main", "things");
  QVERIFY(table);
  QVERIFY(table->dataBytes >= 50 * 8192);
  QVERIFY(table->indexBytes > 0);
  QCOMPARE(table->totalBytes, table->dataBytes + table->indexBytes);
  QVERIFY(stats.databases.value("main").totalBytes >= table->totalBytes);
  QCOMPARE(table->rows, qint64(-1));
  QVERIFY(stats.table("other db", "things"));
  QVERIFY(stats.table("temp", "scratch"));
  QVERIFY(!stats.table("main", "things_view"));
  conn.setExactRowCount("main", "things", 50);
  QCOMPARE(conn.statistics().table("main", "things")->rows, qint64(50));
  QVERIFY(!conn.statistics().table("main", "things")->rowsEstimated);
  QSignalSpy results(&conn, &DbConnection::statementFinished);
  QSignalSpy requests(&conn, &DbConnection::requestStarted);
  conn.refreshStatistics(true);
  QTRY_VERIFY_WITH_TIMEOUT(!conn.statisticsLoading(), 15000);
  QCOMPARE(results.size(), 0);
  QCOMPARE(requests.size(), 0);
  conn.disconnectFromServer();

  auto profile = conn.profile();
  profile.readOnly = true;
  DbConnection readonly(profile);
  QVERIFY(connectAndWait(readonly, ""));
  QTRY_VERIFY_WITH_TIMEOUT(
      !readonly.schemaLoading() && !readonly.statisticsLoading(), 15000);
  QVERIFY2(readonly.lastStatisticsError().isEmpty(),
           qPrintable(readonly.lastStatisticsError()));
  QVERIFY(readonly.statistics().table("main", "things"));
}

void TestDatabaseLive::sqliteLargeDatabaseDefersTableSizes() {
  const auto profile = sqliteProfile(makeSqliteFile(m_dir, "large-storage.db"));
  {
    DbConnection seed(profile);
    QVERIFY(connectAndWait(seed, ""));
    QVERIFY(run(seed, {"CREATE TABLE sample(id INTEGER)"}).results.value(0).ok);
    seed.disconnectFromServer();
  }
  QFile file(profile.filePath);
  QVERIFY(file.open(QIODevice::ReadWrite));
  QVERIFY(file.resize(129LL * 1024 * 1024));
  file.close();
  DbConnection conn(profile);
  QVERIFY(connectAndWait(conn, ""));
  QTRY_VERIFY_WITH_TIMEOUT(!conn.schemaLoading() && !conn.statisticsLoading(),
                           15000);
  QVERIFY(conn.statistics().tableSizesDeferred);
  QVERIFY(!conn.statistics().table("main", "sample"));
  QVERIFY(conn.statistics().databases.value("main").totalBytes > 0);
  conn.refreshStatistics(true);
  QTRY_VERIFY_WITH_TIMEOUT(!conn.statisticsLoading(), 15000);
  QVERIFY(!conn.statistics().tableSizesDeferred);
  QVERIFY(conn.statistics().table("main", "sample"));
}

void TestDatabaseLive::sqliteStorageCancellationPreservesUserQuery() {
  DbConnection conn(sqliteProfile(makeSqliteFile(m_dir, "cancel-storage.db")));
  QVERIFY(connectAndWait(conn, ""));
  QTRY_VERIFY_WITH_TIMEOUT(!conn.schemaLoading() && !conn.statisticsLoading(),
                           15000);
  QSignalSpy finished(&conn, &DbConnection::requestFinished);
  const auto id = conn.execute({"WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL "
                                "SELECT i+1 FROM n) SELECT sum(i) FROM n"});
  QVERIFY(conn.isBusy());
  conn.refreshStatistics(true);
  QVERIFY(conn.statisticsLoading());
  conn.cancelStatistics();
  QVERIFY(!conn.statisticsLoading());
  QVERIFY(conn.isBusy());
  QCOMPARE(finished.size(), 0);
  conn.cancel();
  QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 5000);
  QCOMPARE(finished.first()[0].toULongLong(), id);
  QVERIFY(finished.first()[1].toBool());
  QVERIFY(run(conn, {"SELECT 42"}).results.value(0).ok);
}

void TestDatabaseLive::engineWorkflow(DbEngine engine, const EnvTarget &target,
                                      const QString &database,
                                      const QString &suffix) {
  DbConnectionProfile p;
  p.id = "live-" + suffix;
  p.name = "live " + suffix;
  p.engine = engine;
  p.transport = DbTransport::Docker;
  p.container = target.container;
  p.user = target.user;
  p.database = database;

  if (engine != DbEngine::PostgreSql) {
    DbConnection bad(p);
    QString badErr;
    QVERIFY(!connectAndWait(bad, target.password + "-wrong", &badErr));
    QCOMPARE(bad.state(), DbConnectionState::Failed);
    QVERIFY2(!badErr.trimmed().isEmpty(), "expected a login error message");
    QVERIFY(!bad.hasSessionPassword());
  }

  {
    DbConnectionProfile missing = p;
    missing.container = "lp-no-such-container-xyz";
    DbConnection ghost(missing);
    QString ghostErr;
    QVERIFY(!connectAndWait(ghost, "x", &ghostErr));
    QVERIFY2(ghostErr.contains("No such container", Qt::CaseInsensitive) ||
                 ghostErr.contains("lp-no-such-container-xyz"),
             qPrintable(ghostErr));
  }

  DbConnection conn(p);
  QString err;
  QVERIFY2(connectAndWait(conn, target.password, &err), qPrintable(err));

  const QString table = "lp_live_" + suffix;
  DbTableInfo tmp;
  tmp.name = table;
  const QString q = DbCatalog::quoteIdentifier(engine, table);

  run(conn, {"DROP TABLE IF EXISTS " + q});
  auto out = run(
      conn,
      {QString("CREATE TABLE %1 (id INT PRIMARY KEY, name VARCHAR(50) NOT "
               "NULL, note VARCHAR(100) NULL)")
           .arg(q),
       QString("INSERT INTO %1 (id, name, note) VALUES (1, 'Ann', 'multi word, "
               "with comma'), (2, 'Bob', NULL), (3, 'Cy', 'quote \"x\"')")
           .arg(q),
       QString("SELECT id, name, note FROM %1 ORDER BY id").arg(q),
       QString("UPDATE %1 SET note = 'u' WHERE id > 1").arg(q)});
  QCOMPARE(out.results.size(), 4);
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  QVERIFY2(out.results[1].ok, qPrintable(out.results[1].error));
  QCOMPARE(out.results[1].rowsAffected, qint64(3));
  QVERIFY2(out.results[2].ok, qPrintable(out.results[2].error));
  const auto &rs = out.results[2].resultSets.value(0);
  QCOMPARE(rs.rows.size(), 3);
  QCOMPARE(rs.columns.size(), 3);
  QCOMPARE(rs.columns[1].name.toLower(), QString("name"));
  QCOMPARE(rs.rows[0][1].toString(), QString("Ann"));
  QCOMPARE(rs.rows[0][2].toString(), QString("multi word, with comma"));
  QVERIFY(rs.rows[1][2].isNull());
  QCOMPARE(rs.rows[2][2].toString(), QString("quote \"x\""));
  QVERIFY2(out.results[3].ok, qPrintable(out.results[3].error));
  QCOMPARE(out.results[3].rowsAffected, qint64(2));

  out = run(conn, {"SELECT * FROM lp_definitely_missing_table"});
  QVERIFY(!out.results[0].ok);
  QVERIFY2(out.results[0].error.contains("lp_definitely_missing_table"),
           qPrintable(out.results[0].error));
  out = run(conn, {"SELECT 1 AS still_alive"});
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 1);

  // Values with line breaks, blank lines and nothing in them.
  out =
      run(conn,
          {QString("UPDATE %1 SET note = 'top\n\nend' WHERE id = 1").arg(q),
           QString("UPDATE %1 SET note = '' WHERE id = 3").arg(q),
           QString("SELECT id, note FROM %1 ORDER BY id").arg(q),
           QString("SELECT note FROM %1 WHERE id IN (1, 3) ORDER BY id").arg(q),
           "SELECT 7 AS after"});
  for (const auto &result : std::as_const(out.results))
    QVERIFY2(result.ok, qPrintable(result.error));
  QCOMPARE(out.results[2].resultSets.value(0).rows.size(), 3);
  QCOMPARE(cell(out.results[2], 0, 1).toString(), QString("top\n\nend"));
  QCOMPARE(cell(out.results[2], 2, 1).toString(), QString());
  // sqlcmd prints a single column as plain lines, so a line break in a value
  // looks like the next row.
  if (engine != DbEngine::SqlServer) {
    QCOMPARE(out.results[3].resultSets.value(0).rows.size(), 2);
    QCOMPARE(cell(out.results[3], 0, 0).toString(), QString("top\n\nend"));
  }
  QCOMPARE(cell(out.results[4], 0, 0).toInt(), 7);

  // An open quote must not swallow the statements after it, or hang.
  out = run(conn, {"SELECT 'never closed"});
  QVERIFY(out.finished);
  QVERIFY(!out.results.value(0).ok);
  out = run(conn, {"SELECT 2 AS still_alive"});
  QVERIFY2(out.results.value(0).ok, qPrintable(out.results.value(0).error));
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 2);

  // Routine bodies with semicolons, split the way the editor splits them.
  QString script;
  if (engine == DbEngine::MySql) {
    script = "DROP PROCEDURE IF EXISTS lp_live_routine;\n"
             "DELIMITER //\n"
             "CREATE PROCEDURE lp_live_routine()\n"
             "BEGIN\n  DECLARE n INT DEFAULT 1;\n  SET n = n + 41;\n"
             "  SELECT n AS answer;\nEND//\n"
             "DELIMITER ;\n"
             "CALL lp_live_routine();\n"
             "DROP PROCEDURE lp_live_routine;\n";
  } else if (engine == DbEngine::PostgreSql) {
    script = "CREATE OR REPLACE FUNCTION lp_live_routine() RETURNS int AS $f$\n"
             "DECLARE n int := 1;\nBEGIN\n  n := n + 41;\n  RETURN n;\nEND;\n"
             "$f$ LANGUAGE plpgsql;\n"
             "SELECT lp_live_routine() AS answer;\n"
             "DROP FUNCTION lp_live_routine();\n";
  } else {
    script = "DECLARE @n int = 1;\nSET @n = @n + 41;\n"
             "SELECT @n AS answer;\n";
  }
  QStringList statements;
  for (const auto &part : SqlStatementSplitter::split(script, engine))
    statements << part.text;
  out = run(conn, statements);
  bool answered = false;
  for (const auto &result : std::as_const(out.results)) {
    QVERIFY2(result.ok, qPrintable(result.error));
    for (const auto &set : result.resultSets)
      answered = answered || (set.columns.value(0).name == "answer" &&
                              set.rows.value(0).value(0).toInt() == 42);
  }
  QVERIFY(answered);

  out = run(conn,
            {QString("SELECT N'héllo 世界' AS u")
                 .replace("N'", engine == DbEngine::SqlServer ? "N'" : "'")});
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  QCOMPARE(cell(out.results[0], 0, 0).toString(), QString("héllo 世界"));

  QVERIFY2(waitForTable(conn, table), "table missing from schema");
  const DbTableInfo *info = conn.schema().findByName(table);
  QVERIFY2(info, "table missing from schema");
  QCOMPARE(info->columns.size(), 3);
  QVERIFY(info->columns[0].primaryKey);
  QVERIFY(!info->columns[1].nullable);
  QVERIFY(info->columns[2].nullable);
  QVERIFY(!conn.databases().isEmpty());

  QTRY_VERIFY_WITH_TIMEOUT(!conn.schemaLoading() && !conn.statisticsLoading(),
                           15000);
  QVERIFY2(conn.lastStatisticsError().isEmpty(),
           qPrintable(conn.lastStatisticsError()));
  const auto *storage = conn.statistics().table(info->schema, table);
  QVERIFY2(storage, "table storage missing");
  QVERIFY(storage->totalBytes > 0);
  QVERIFY(storage->dataBytes >= 0);
  QVERIFY(storage->indexBytes >= 0);
  QCOMPARE(storage->totalBytes, storage->dataBytes + storage->indexBytes);
  QVERIFY(storage->rowsEstimated);
  QVERIFY(!conn.statistics().databases.isEmpty());

  if (engine == DbEngine::PostgreSql) {

    out = run(conn, {"\\dt"});
    QVERIFY2(out.results.value(0).ok, qPrintable(out.results.value(0).error));
    QVERIFY(out.results[0].hasRows());
    bool listed = false;
    for (const auto &row : out.results[0].resultSets[0].rows) {
      listed = listed || row.value(1).toString() == table;
    }
    QVERIFY2(listed, "\\dt did not list the test table");
  }

  out = run(conn,
            {"SELECT 1 AS a", "SELECT * FROM lp_definitely_missing_table",
             "SELECT 3 AS c"},
            false);
  QCOMPARE(out.results.size(), 3);
  QVERIFY(out.results[0].ok);
  QVERIFY(!out.results[1].ok);
  QVERIFY(out.results[2].ok);
  QCOMPARE(cell(out.results[2], 0, 0).toInt(), 3);

  QString sleepSql;
  switch (engine) {
  case DbEngine::SqlServer:
    sleepSql = "WAITFOR DELAY '00:00:20'";
    break;
  case DbEngine::PostgreSql:
    sleepSql = "SELECT pg_sleep(20)";
    break;
  default:
    sleepSql = "SELECT SLEEP(20)";
    break;
  }
  {
    QSignalSpy finished(&conn, &DbConnection::requestFinished);
    const quint64 id = conn.execute({sleepSql});
    Q_UNUSED(id)
    QTest::qWait(700);
    QVERIFY(conn.isBusy());
    conn.cancel();
    QVERIFY(finished.count() > 0 || finished.wait(5000));
    QVERIFY(finished.last().at(1).toBool());
  }
  out = run(conn, {"SELECT 42 AS after_cancel"});
  QVERIFY2(out.finished, "no reply after cancel");
  QVERIFY2(out.results.value(0).ok, qPrintable(out.results.value(0).error));
  QCOMPARE(cell(out.results[0], 0, 0).toInt(), 42);

  // A trailing comment must not hide the end of the statement, and a plan must
  // leave the session usable.
  out = run(conn, {"SELECT 6 AS six -- note"});
  QVERIFY2(out.finished, "a trailing comment swallowed the end marker");
  QCOMPARE(cell(out.results.value(0), 0, 0).toInt(), 6);
  out = run(conn, {DbCatalog::explainStatement(engine, "SELECT * FROM " + q),
                   "SELECT 7 AS seven"});
  QVERIFY2(out.finished, "no reply to the plan");
  QCOMPARE(out.results.size(), 2);
  QVERIFY2(out.results[0].ok, qPrintable(out.results[0].error));
  QVERIFY(out.results[0].hasRows());
  QCOMPARE(cell(out.results[1], 0, 0).toInt(), 7);
  if (engine == DbEngine::PostgreSql) {
    out = run(conn, {"\\nonsense", "\\connect lp_no_such_database"}, false);
    QVERIFY(!out.results.value(0, {}).ok);
    QVERIFY(!out.results.value(1, {}).ok);
    conn.disconnectFromServer();
    QVERIFY(connectAndWait(conn, target.password));
  }

  run(conn, {"DROP TABLE " + q});
  disconnectInsideHandler(conn, "SELECT 1");
  QVERIFY(connectAndWait(conn, target.password));
  out = run(conn, {"SELECT 5 AS five"});
  QVERIFY2(out.results.value(0).ok, qPrintable(out.results.value(0).error));
  conn.disconnectFromServer();
}

void TestDatabaseLive::missingClientProgramGivesAHelpfulError() {

  const QByteArray oldPath = qgetenv("PATH");
  qputenv("PATH", "/nonexistent");
  DbConnectionProfile p;
  p.id = "nopsql";
  p.name = "no psql";
  p.engine = DbEngine::PostgreSql;
  p.transport = DbTransport::Direct;
  {
    DbConnection conn(p);
    QString err;
    QVERIFY(!connectAndWait(conn, "pw", &err));
    QCOMPARE(conn.state(), DbConnectionState::Failed);
    QVERIFY2(err.contains("psql"), qPrintable(err));
    QVERIFY(!conn.hasSessionPassword());
  }

  p.transport = DbTransport::Docker;
  p.container = "whatever";
  {
    DbConnection conn(p);
    QString err;
    QVERIFY(!connectAndWait(conn, "pw", &err));
    QVERIFY2(err.contains("docker"), qPrintable(err));
  }
  qputenv("PATH", oldPath);
}

void TestDatabaseLive::sqlServerWorkflow() {
  const EnvTarget t = targetFromEnv("LIGHTPAD_TEST_MSSQL");
  if (!t.valid) {
    QSKIP("LIGHTPAD_TEST_MSSQL not set");
  }
  engineWorkflow(DbEngine::SqlServer, t, "master", "mssql");
}

void TestDatabaseLive::postgresWorkflow() {
  const EnvTarget t = targetFromEnv("LIGHTPAD_TEST_PG");
  if (!t.valid) {
    QSKIP("LIGHTPAD_TEST_PG not set");
  }
  engineWorkflow(DbEngine::PostgreSql, t, "postgres", "pg");
}

void TestDatabaseLive::mysqlWorkflow() {
  const EnvTarget t = targetFromEnv("LIGHTPAD_TEST_MYSQL");
  if (!t.valid) {
    QSKIP("LIGHTPAD_TEST_MYSQL not set");
  }

  engineWorkflow(DbEngine::MySql, t, "lp_live_db", "mysql");
}

QTEST_MAIN(TestDatabaseLive)
#include "test_databaselive.moc"
