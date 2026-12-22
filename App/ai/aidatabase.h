#ifndef AIDATABASE_H
#define AIDATABASE_H

#include "../database/dbcatalog.h"
#include "aitools.h"

class DatabaseManager;

namespace AiDatabase {

// True only for statements that are known to just read. Anything that is not
// recognised, including calls to functions that are not built in, counts as
// changing data. Stricter than the SQL panel's own classification.
bool isReadOnly(const QString &sql, DbEngine engine, QString *why = nullptr);

// Tables, columns and types, and the SQL dialect. Never the host, user,
// file, password or name of the connection.
QString schemaText(const DbSchema &schema, DbEngine engine,
                   const QStringList &tables = {});

// The rows as text, with a limit, and without values of columns that look
// like credentials.
QString resultText(const DbStatementResult &result, int maxRows);

// A script for the SQL editor, tied to one connection and marked as a draft.
QString draft(const QString &sql, const QString &connectionName,
              DbEngine engine);
bool isDraft(const QString &script);

// describe_schema and run_sql, on the connections of `manager`.
void addTools(AiToolHost &host, DatabaseManager *manager);

} // namespace AiDatabase

#endif
