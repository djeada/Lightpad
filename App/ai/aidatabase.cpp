#include "aidatabase.h"

#include "../database/databasemanager.h"
#include "../database/sqlstatementsplitter.h"
#include "airedactor.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>
#include <optional>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("AiDatabase", text);
}

const QString kDraftMark = QStringLiteral("-- AI draft:");
constexpr int kMaxRows = 50;

// Replaces literals and quoted names so that keywords inside them do not
// count. No value when the text could be read differently by the server.
std::optional<QString> skeleton(const QString &sql) {
  // Backslashes start client commands in psql and mysql ("\!" runs a shell)
  // and escape quotes only in some dialects; "$$" and "/*!" also mean
  // different things to different servers.
  if (sql.contains('\\') || sql.contains(QLatin1String("$$")) ||
      sql.contains(QLatin1String("/*")) || sql.contains(QChar(0)))
    return std::nullopt;
  static const QRegularExpression dollarQuote(
      QStringLiteral("\\$[A-Za-z_]\\w*\\$"));
  if (sql.contains(dollarQuote))
    return std::nullopt;
  QString out;
  for (qsizetype i = 0; i < sql.size(); ++i) {
    const QChar ch = sql.at(i);
    if (ch == '\'' || ch == '"' || ch == '`') {
      const qsizetype end = sql.indexOf(ch, i + 1);
      if (end < 0)
        return std::nullopt;
      out += ch == '\'' ? QLatin1String(" 0 ") : QLatin1String(" quoted_ ");
      i = end;
    } else if (ch == '-' && i + 1 < sql.size() && sql.at(i + 1) == '-') {
      const qsizetype end = sql.indexOf('\n', i);
      if (end < 0)
        break;
      out += ' ';
      i = end;
    } else if (ch == '#') {
      return std::nullopt; // A comment in MySQL, an operator elsewhere.
    } else {
      out += ch;
    }
  }
  return out.simplified().toLower();
}

const QSet<QString> &safeFunctions() {
  static const QSet<QString> names{"count",
                                   "sum",
                                   "avg",
                                   "min",
                                   "max",
                                   "total",
                                   "abs",
                                   "round",
                                   "ceil",
                                   "ceiling",
                                   "floor",
                                   "trunc",
                                   "truncate",
                                   "mod",
                                   "power",
                                   "sqrt",
                                   "sign",
                                   "exp",
                                   "ln",
                                   "log",
                                   "greatest",
                                   "least",
                                   "coalesce",
                                   "nullif",
                                   "ifnull",
                                   "iif",
                                   "isnull",
                                   "cast",
                                   "convert",
                                   "try_cast",
                                   "lower",
                                   "upper",
                                   "length",
                                   "char_length",
                                   "octet_length",
                                   "substr",
                                   "substring",
                                   "trim",
                                   "ltrim",
                                   "rtrim",
                                   "replace",
                                   "concat",
                                   "concat_ws",
                                   "left",
                                   "right",
                                   "lpad",
                                   "rpad",
                                   "instr",
                                   "position",
                                   "strpos",
                                   "split_part",
                                   "reverse",
                                   "initcap",
                                   "group_concat",
                                   "string_agg",
                                   "array_agg",
                                   "json_agg",
                                   "jsonb_agg",
                                   "json_group_array",
                                   "json_extract",
                                   "json_object",
                                   "date",
                                   "time",
                                   "datetime",
                                   "strftime",
                                   "julianday",
                                   "unixepoch",
                                   "date_trunc",
                                   "date_part",
                                   "extract",
                                   "date_format",
                                   "datediff",
                                   "date_add",
                                   "date_sub",
                                   "timestampdiff",
                                   "to_char",
                                   "to_date",
                                   "to_timestamp",
                                   "now",
                                   "curdate",
                                   "year",
                                   "month",
                                   "day",
                                   "hour",
                                   "minute",
                                   "second",
                                   "week",
                                   "quarter",
                                   "dayofweek",
                                   "last_day",
                                   "age",
                                   "row_number",
                                   "rank",
                                   "dense_rank",
                                   "ntile",
                                   "lag",
                                   "lead",
                                   "first_value",
                                   "last_value",
                                   "nth_value",
                                   "percent_rank",
                                   "cume_dist",
                                   "percentile_cont",
                                   "percentile_disc",
                                   "stddev",
                                   "variance",
                                   "typeof",
                                   "exists",
                                   "any",
                                   "all",
                                   "some",
                                   "in",
                                   "over",
                                   "filter",
                                   "values",
                                   "group",
                                   "within",
                                   "using",
                                   "on",
                                   "and",
                                   "or",
                                   "not",
                                   "as",
                                   "by",
                                   "from",
                                   "where",
                                   "when",
                                   "then",
                                   "else",
                                   "case",
                                   "select",
                                   "union",
                                   "except",
                                   "intersect",
                                   "between",
                                   "like",
                                   "is",
                                   "having",
                                   "join",
                                   "lateral",
                                   "interval",
                                   "numeric",
                                   "decimal",
                                   "varchar",
                                   "char",
                                   "partition",
                                   "rollup",
                                   "cube",
                                   "sets",
                                   "distinct",
                                   "with",
                                   "materialized",
                                   "limit",
                                   "offset"};
  return names;
}

const char *engineName(DbEngine engine) {
  switch (engine) {
  case DbEngine::Sqlite:
    return "SQLite";
  case DbEngine::PostgreSql:
    return "PostgreSQL";
  case DbEngine::MySql:
    return "MySQL/MariaDB";
  case DbEngine::SqlServer:
    return "SQL Server (T-SQL)";
  }
  return "SQL";
}

DbConnection *target(DatabaseManager *manager, const QJsonObject &arguments,
                     QString *error) {
  const QString name = arguments["connection"].toString();
  DbConnection *connection = name.isEmpty() ? manager->activeConnection()
                                            : manager->connectionByName(name);
  if (!connection)
    *error = name.isEmpty() ? tr("No database connection is selected.")
                            : tr("There is no connection with this name.");
  else if (!connection->isConnected())
    *error = tr("The database is not connected. The user has to connect it.");
  else
    return connection;
  return nullptr;
}

} // namespace

bool AiDatabase::isReadOnly(const QString &sql, DbEngine engine, QString *why) {
  const auto no = [why](const QString &reason) {
    if (why)
      *why = reason;
    return false;
  };
  const auto text = skeleton(sql);
  if (!text)
    return no(tr("It contains constructs that cannot be checked reliably."));
  bool any = false;
  for (QString statement : text->split(';', Qt::SkipEmptyParts)) {
    statement = statement.trimmed();
    if (statement.isEmpty())
      continue;
    any = true;
    const QString first =
        statement.section(QRegularExpression("[^a-z_]"), 0, 0);
    if (first == QLatin1String("pragma")) {
      static const QRegularExpression harmless(QStringLiteral(
          "^pragma (?:\\w+\\.)?(?:table_info|table_xinfo|table_list|"
          "index_list|index_info|index_xinfo|foreign_key_list|database_list|"
          "compile_options)(?: ?\\([^)=]*\\))?$"));
      if (engine != DbEngine::Sqlite || !harmless.match(statement).hasMatch())
        return no(tr("This PRAGMA can change settings."));
      continue;
    }
    static const QSet<QString> starts{"select", "with",     "values", "explain",
                                      "show",   "describe", "desc",   "table"};
    if (!starts.contains(first))
      return no(tr("%1 is not a statement that only reads.")
                    .arg(first.isEmpty() ? tr("This") : first.toUpper()));
    // EXPLAIN ANALYZE runs the statement; keywords below catch the rest.
    static const QRegularExpression writes(QStringLiteral(
        "\\b(insert|update|delete|merge|upsert|into|create|alter|drop|truncate|"
        "grant|revoke|call|do|execute|exec|copy|lock|share|attach|detach|"
        "vacuum|"
        "analyze|analyse|reindex|refresh|set|begin|commit|rollback|outfile|"
        "dumpfile|load|handler|procedure)\\b(?! ?\\()"));
    const auto match = writes.match(statement);
    if (match.hasMatch())
      return no(tr("It contains %1.").arg(match.captured(1).toUpper()));
    static const QRegularExpression calls(QStringLiteral("([\\w.]+) ?\\("));
    auto found = calls.globalMatch(statement);
    while (found.hasNext()) {
      const QString name = found.next().captured(1);
      static const QRegularExpression commonTable(
          QStringLiteral("(?:^with(?: recursive)?|,) %1 ?\\([^()]*\\) as"));
      if (safeFunctions().contains(name))
        continue;
      // "with t(a, b) as (...)" names columns, it calls nothing.
      if (first == QLatin1String("with") && !name.contains('.') &&
          QRegularExpression(commonTable.pattern().arg(name))
              .match(statement)
              .hasMatch())
        continue;
      return no(tr("It calls %1(), which may have side effects.").arg(name));
    }
  }
  return any || no(tr("There is no statement."));
}

QString AiDatabase::schemaText(const DbSchema &schema, DbEngine engine,
                               const QStringList &tables) {
  QString text = QStringLiteral("SQL dialect: %1\n").arg(engineName(engine));
  int count = 0;
  for (const DbTableInfo &table : schema.tables) {
    const QString name = table.schema.isEmpty()
                             ? table.name
                             : table.schema + QLatin1Char('.') + table.name;
    if (!tables.isEmpty() && !tables.contains(name, Qt::CaseInsensitive) &&
        !tables.contains(table.name, Qt::CaseInsensitive))
      continue;
    if (++count > 200) {
      text += QStringLiteral("(More tables exist.)\n");
      break;
    }
    QStringList columns;
    for (const DbColumnInfo &column : table.columns) {
      QString line = column.name + ' ' + column.type;
      if (column.primaryKey)
        line += QLatin1String(" PRIMARY KEY");
      columns << line.trimmed();
    }
    text += QStringLiteral("%1(%2)\n").arg(name, columns.join(", "));
  }
  return count == 0 ? text + QStringLiteral("No tables are known.\n") : text;
}

QString AiDatabase::resultText(const DbStatementResult &result, int maxRows) {
  if (!result.ok)
    return tr("Error: %1").arg(result.error);
  QString text;
  for (const DbResultSet &set : result.resultSets) {
    QStringList header;
    QVector<bool> hidden;
    for (const DbColumn &column : set.columns) {
      header << column.name;
      hidden << AiRedactor::isSensitiveName(column.name);
    }
    text += header.join(QLatin1String(" | ")) + '\n';
    for (qsizetype row = 0; row < qMin<qsizetype>(set.rows.size(), maxRows);
         ++row) {
      QStringList cells;
      for (qsizetype i = 0; i < set.rows[row].size(); ++i) {
        const QVariant &value = set.rows[row][i];
        cells << (value.isNull()    ? QStringLiteral("NULL")
                  : hidden.value(i) ? AiRedactor::Marker
                  : value.typeId() == QMetaType::QByteArray
                      ? QStringLiteral("(binary)")
                      : value.toString().simplified().left(200));
      }
      text += cells.join(QLatin1String(" | ")) + '\n';
    }
    if (set.rows.size() > maxRows || set.truncated)
      text += tr("(Only the first %1 rows are shown.)\n").arg(maxRows);
  }
  if (result.rowsAffected >= 0 && result.resultSets.isEmpty())
    text += tr("%1 rows affected.\n").arg(result.rowsAffected);
  return text.isEmpty() ? tr("Done, without a result.") : text;
}

QString AiDatabase::draft(const QString &sql, const QString &connectionName,
                          DbEngine engine) {
  QString text;
  if (!connectionName.isEmpty())
    text += QStringLiteral("-- connection: %1\n")
                .arg(QString(connectionName).remove('\n'));
  text += kDraftMark + ' ' +
          tr("%1. Read it before you run it.")
              .arg(QLatin1String(engineName(engine))) +
          '\n';
  QString why;
  if (!isReadOnly(sql, engine, &why))
    text +=
        QStringLiteral("-- ") + tr("This may change data: %1").arg(why) + '\n';
  return text + '\n' + sql.trimmed() + '\n';
}

bool AiDatabase::isDraft(const QString &script) {
  return script.left(2000).contains(kDraftMark);
}

void AiDatabase::addTools(AiToolHost &host, DatabaseManager *manager) {
  const QJsonObject connection{
      {"type", "string"},
      {"description", "Connection name; the selected one if left out"}};

  AiTool describe;
  describe.name = QStringLiteral("describe_schema");
  describe.description = QStringLiteral(
      "Tables, columns and SQL dialect of a connected database.");
  describe.risk = AiRisk::ReadOnly;
  describe.sensitive = true;
  describe.parameters = {
      {"type", "object"},
      {"additionalProperties", false},
      {"properties",
       QJsonObject{{"connection", connection},
                   {"tables",
                    QJsonObject{{"type", "array"},
                                {"items", QJsonObject{{"type", "string"}}}}}}}};
  describe.prepare = [manager](const QJsonObject &arguments,
                               AiApproval *approval, QString *error) {
    DbConnection *database = target(manager, arguments, error);
    if (!database)
      return false;
    approval->title = tr("Share the table and column names of \"%1\" with "
                         "the model")
                          .arg(database->profile().name);
    return true;
  };
  describe.run = [manager](AiToolRun *run) {
    QString error;
    DbConnection *database = target(manager, run->arguments, &error);
    if (!database)
      return run->finish(false, error);
    QStringList tables;
    for (const QJsonValue &table : run->arguments["tables"].toArray())
      tables << table.toString();
    run->finish(true, schemaText(database->schema(), database->profile().engine,
                                 tables));
  };
  host.add(describe);

  AiTool query;
  query.name = QStringLiteral("run_sql");
  query.description = QStringLiteral(
      "Run one SQL statement on a connected database and get up to 50 rows. "
      "The user approves every statement. Prefer statements that only read.");
  query.risk = AiRisk::Execute;
  query.timeoutMs = 60000;
  query.parameters = {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", QJsonArray{"sql"}},
      {"properties", QJsonObject{{"connection", connection},
                                 {"sql", QJsonObject{{"type", "string"}}}}}};
  query.prepare = [manager](const QJsonObject &arguments, AiApproval *approval,
                            QString *error) {
    DbConnection *database = target(manager, arguments, error);
    if (!database)
      return false;
    const DbEngine engine = database->profile().engine;
    const QString sql = arguments["sql"].toString();
    if (SqlStatementSplitter::split(sql, engine).size() != 1) {
      *error = tr("Send exactly one statement.");
      return false;
    }
    approval->title =
        tr("Run SQL on \"%1\" (%2)")
            .arg(database->profile().name, QLatin1String(engineName(engine)));
    approval->detail = sql;
    QString why;
    if (!isReadOnly(sql, engine, &why)) {
      approval->elevated = true;
      approval->warning =
          tr("This statement may change the database. %1").arg(why);
    }
    return true;
  };
  query.run = [manager](AiToolRun *run) {
    QString error;
    DbConnection *database = target(manager, run->arguments, &error);
    if (!database)
      return run->finish(false, error);
    if (database->isBusy())
      return run->finish(false, tr("The connection is busy with a query."));
    auto request = std::make_shared<quint64>(0);
    auto output = std::make_shared<QString>();
    auto ok = std::make_shared<bool>(true);
    // Results may arrive before execute() has returned the id.
    QObject::connect(database, &DbConnection::statementFinished, run,
                     [=](quint64 id, int, const DbStatementResult &result) {
                       if (*request != 0 && id != *request)
                         return;
                       *ok = *ok && result.ok;
                       *output += resultText(result, kMaxRows);
                     });
    QObject::connect(database, &DbConnection::requestFinished, run,
                     [=](quint64 id, bool cancelled) {
                       if (*request != 0 && id != *request)
                         return;
                       run->finish(*ok && !cancelled,
                                   cancelled ? tr("Cancelled.") : *output);
                     });
    QObject::connect(database, &DbConnection::stateChanged, run,
                     [=](DbConnectionState state) {
                       if (state != DbConnectionState::Connected)
                         run->finish(false, tr("The connection was lost."));
                     });
    QObject::connect(run, &AiToolRun::cancelled, database,
                     &DbConnection::cancel);
    *request = database->execute({run->arguments["sql"].toString()});
  };
  host.add(query);
}
