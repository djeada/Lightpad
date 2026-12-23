# Database Tools

Lightpad has a built-in database workbench: connect to several databases at
once, browse their schema, run SQL from any editor tab or from a console, and
look at the results as grids, exports and column statistics.

| Engine                | How Lightpad talks to it                                   |
|-----------------------|------------------------------------------------------------|
| SQLite                | Native SQLite, on its own worker thread                      |
| SQL Server            | `sqlcmd`, on this machine or inside a Docker container     |
| PostgreSQL            | `psql`, on this machine or inside a Docker container       |
| MySQL / MariaDB       | `mysql` / `mariadb`, on this machine or inside a container |

The client-based engines keep **one client process alive per connection**, so
`USE`, `SET`, transactions and temp tables behave like a real session.
Running the client through `docker exec` means a database in a container needs
nothing installed on the host but Docker.

## Getting started

1. Open the panel: **Database → Database Panel** (`Ctrl+Shift+D`).
2. Click **+** (New connection). The dialog starts with where your database
   might already be:
   * **Found in this project**: `DATABASE_URL` and similar variables (or
     `DB_HOST`/`DB_USER`/…, `POSTGRES_*`, `MYSQL_*`, `PG*`) in the project's
     `.env` files, database services in `compose.yaml`/`docker-compose.yml`,
     and SQLite files such as `db.sqlite3`.
   * **Running in Docker**: database containers; the user, database and
     password are read from the container's environment.
   * **Templates**: local PostgreSQL, MySQL, MariaDB, SQL Server, CockroachDB
     and YugabyteDB; the same engines inside Docker; SQLite files and an
     in-memory scratch database; and managed services (Supabase, Neon, Amazon
     RDS/Aurora, Google Cloud SQL, Azure, PlanetScale, DigitalOcean, Heroku,
     Render, Railway, CockroachDB Cloud, Timescale, TiDB Cloud). Cloud
     templates set the port, user, database and TLS mode the service expects
     and say where to find the rest.
   Or paste a **connection URL** at the top; see below for the formats.
3. The form shows only what the chosen engine and transport use. Its
   **Connection URL** field stays in sync with the fields; paste a URL there
   to fill them in. **Copy** copies the URL without the password.
4. **Test Connection** reports the server version and the time it took, then
   **Save & Connect**.
5. Type SQL in the console and press `Ctrl+Enter`, or open a `.sql` file and
   press `F9`.

### Connection URLs

Anything the usual tools and cloud consoles hand out is understood:

| Form | Example |
|------|---------|
| URL | `postgresql://user:pw@host:5432/db?sslmode=require`, `mysql://user@host/db?ssl-mode=REQUIRED`, `sqlserver://sa@host:1433?database=master` |
| SQLAlchemy / Prisma | `postgresql+psycopg2://…`, `mysql+pymysql://…`, `sqlite:///relative.db`, `sqlite:////abs/path.db`, `file:./dev.db` |
| JDBC | `jdbc:postgresql://…`, `jdbc:mysql://…?useSSL=false`, `jdbc:sqlserver://host:1433;databaseName=db;user=sa;encrypt=true` |
| ADO.NET / ODBC | `Server=tcp:host,1433;Initial Catalog=db;User ID=u;Password=p;`, Npgsql `Host=…;Username=…`, MySQL `Server=…;Uid=…;Pwd=…`, `Driver={PostgreSQL Unicode};…` |
| libpq | `host=… port=… dbname=… user=… sslmode=verify-full` |
| `.env` line | `DATABASE_URL="postgres://…"` |

Relative SQLite paths resolve against the project folder. A password in the
URL is used for the session and never saved.

### Passwords and encryption

**Password** has three sources: *Ask once per session* (the default; the
password stays in memory until Lightpad closes), *No password* (trust, peer
or certificate authentication), and *From an environment variable*, read
from Lightpad's environment or, failing that, the project's `.env` /
`.env.local` each time the connection opens.

**Encryption** (PostgreSQL, MySQL/MariaDB) uses libpq's names: *Off*,
*Prefer*, *Require TLS*, *verify the certificate*, *verify certificate and
host*. Lightpad passes them as `PGSSLMODE` to psql, `--ssl-mode` to MySQL's
client, and `--ssl`/`--skip-ssl`/`--ssl-verify-server-cert` to MariaDB's
client (detected from `--version`, also inside containers). SQL Server
connections keep the *Trust the server certificate* switch.

### Your own templates

Add templates (or replace built-in ones by `id`) in
`~/.config/Lightpad/Lightpad/database/connection_templates.json`:

```json
{
  "categories": ["Team"],
  "templates": [
    {
      "id": "team.staging",
      "category": "Team",
      "name": "Staging PostgreSQL",
      "engine": "postgresql",
      "description": "The shared staging database.",
      "help": "Ask #infra for access.",
      "host": "staging-db.internal",
      "port": 5432,
      "user": "",
      "userPlaceholder": "your.name",
      "database": "app",
      "sslMode": "verify-full"
    }
  ]
}
```

Fields: `engine` (`postgresql`, `mysql`, `sqlserver`, `sqlite`), `transport`
(`docker`), `host`, `port`, `user`, `database`, `file`, `sslMode`,
`trustServerCertificate`, `password` (`"none"`), `readOnly`, `color`, and the
`hostPlaceholder`/`userPlaceholder`/`databasePlaceholder`, `help`, `docs` and
`keywords` shown in the dialog.

The schema browser, SQL Console, completion popup, result grids, Messages,
Storage and Insights follow the
editor font size. `Ctrl++` / `Ctrl+-` update inspection text and row heights as
well. Drag the dividers to resize sections, or use **Expand** in the panel title
bar for a full-size window; **Restore** returns it to the workspace.

## Running SQL

| Where | Shortcut | What runs |
|-------|----------|-----------|
| Console | `Ctrl+Enter` | The selection, or the statement under the caret |
| Console | `Ctrl+Shift+Enter` | Every statement in the console |
| Editor tab | `F9` | The selection, or the statement under the caret |
| Editor tab | `Shift+F9` | The whole script |
| Editor tab / console | `Ctrl+F9` | The execution plan (`EXPLAIN`, `SHOWPLAN_ALL`) |
| Console | `Alt+Up` / `Alt+Down` | Older / newer statements from the history |

The toolbar labels these actions **Run statement** (or **Run selection**) and
**Run script**. For setup scripts containing `CREATE TABLE` followed by `INSERT`,
choose **Run script** so the table is created before the data is inserted.

The statement under the caret is highlighted lightly in the console. Statements
are split on `;` with awareness of quotes, comments, PostgreSQL `$$ … $$`
bodies, MySQL `#` comments and `DELIMITER` lines, T-SQL `GO` batches and
`BEGIN … END` blocks (also SQLite trigger bodies). In T-SQL, variables end with
their batch, so statements between two `GO` lines run as one if they `DECLARE`
any; a `CREATE PROCEDURE` among them still runs on its own.

**Choosing the connection.** Queries run against the active connection (status
bar chip, connection box in the panel). A script can pin its own with a comment
in its first lines:

```sql
-- connection: Local SQL Server
SELECT TOP 10 * FROM sys.tables;
```

`Database → New SQL Query` (`Ctrl+Shift+Q`) opens an editor tab and adds that
header when you have more than one connection.

## Results

* **Results** — one grid per result set (stored procedures may return several).
  Click a header to sort (numbers sort numerically, `NULL`s first), type in the
  filter box to narrow rows, double-click a cell to see the full value (JSON is
  pretty-printed). `Ctrl+C` copies the selection as tab-separated text,
  `Ctrl+Shift+C` adds headers; **Copy as** offers CSV, JSON, Markdown and SQL
  `INSERT`; **Export** writes the visible rows to a file.
* **Messages** — a log of every statement with timing, row counts, server
  messages and errors.
* **Insights** — per-column profile of the result: kind, completeness (NULLs),
  distinct values, min/max, mean/median and the most frequent values.

SQLite SQL results stop fetching after 10 000 rows (or approximately 64 MiB),
with one additional row checked to detect more data. The total is marked unknown
when fetching stops early. At least one row is retained so a single large value
can still be saved. Other engines retain at most 10 000 rows per result.

**Table browsing.** Double-click a table or view, or choose **Browse data…**.
Use **Previous**, **Next**, **Reload**, and the page-size selector (25–1000 rows).
Only one page is retained. Filtering searches the entire table; clicking a header
sorts in the database. Both reset browsing to the first page. Page queries use a
stable order and fetch one additional row to enable **Next**, without a mandatory
`COUNT(*)`. Pages use SQL offsets, so deep pages may take longer and concurrent
changes can shift rows between pages. **Count rows** remains an explicit action.
Copy, export, and Insights use the loaded page. SQL result filters explicitly
say **Filter loaded rows**.

**Binary values.** BLOBs remain byte arrays. Double-click to inspect a bounded
hex or UTF-8 preview and use **Save bytes…** to save the complete value. Text values
can also be saved; very large text previews are bounded. CSV/JSON encode BLOBs
as hex strings, and SQL exports use the engine's binary-literal syntax.

## Schema browser

Each connection is a tree of schemas → tables/views → columns (with types,
`NOT NULL` and primary keys). The filter box matches table and column names.
Right-click a table for:

* **Browse data…** (also double-click), **Count rows**, **Show columns**
* **Storage and row count…** — open the selected table in the Storage tab
* **Profile columns…** — loads up to 10 000 rows and opens Insights
* **Generate SQL** — `SELECT` with all columns, `INSERT`/`UPDATE` templates,
  original SQLite creation SQL (approximate `CREATE TABLE` for other engines)

Select an object and use **Actions**, `Shift+F10`, or the Menu key for the same
context menu. `Enter` opens a selected table. A column's menu also opens its
parent table or its storage details. **Object** and **Size** are separate
columns; full names, types, and byte counts are available in tooltips.

SQLite's **Inspect structure…** opens Columns, Indexes, Foreign keys, Triggers,
and Creation SQL tabs. Generated/hidden fields and defaults are included.
SQLite creation SQL comes from the original schema, preserving constraints and
expressions. Attached databases and temporary tables appear under their own
schema names. Catalog queries are not subject to the user result-row cap.

The tree refreshes by itself after `CREATE`/`ALTER`/`DROP` (and SQLite `ATTACH`/`DETACH`). SQL Server and
PostgreSQL show the database selected in the toolbar; MySQL shows every
database as a node.

## Database and table storage

The browser shows database and table allocations beside their names. Open
**Storage** for sortable **Rows**, **Data**, **Indexes**, and **Total** columns.
Sizes use binary units (KiB, MiB, GiB); tooltips show the full byte count.
`≈` marks estimates and `—` means unavailable. Ordinary views have no table
allocation. Select a table to **Browse table** or **Count rows**; counting updates
the displayed total without replacing open query grids.

* **SQLite:** database page allocations and per-table/index pages from `dbstat`.
  Database totals include internal and free pages; database tooltips list free
  space and WAL size separately. Attached and temporary databases are included.
  Automatic table-size inspection is deferred when a database file plus its WAL
  exceeds 128 MiB. **Refresh sizes** explicitly loads those table allocations.
  SQLite builds without `dbstat` still show database totals and explain why table
  sizes are unavailable.
* **PostgreSQL:** table, index, and TOAST allocations; row counts are planner
  estimates. Partition parents report their own storage, with children listed
  separately.
* **MySQL / MariaDB:** catalog allocations and row estimates, which depend on
  the storage engine. Database totals sum visible table allocations.
* **SQL Server:** reserved table/index pages and estimated row counts. Database
  allocation includes data and log files. Table statistics require database-state
  permissions; missing permissions leave sizes unavailable.

Schema changes refresh storage metadata, as do completed writes. **Refresh sizes**
can refresh it on demand and changes to **Cancel refresh** while loading. Metadata
queries stay out of query history and result tabs; cancelling a queued refresh
leaves a running user query alone. Server-engine cancellation can reconnect the
client, as described below. Exact `COUNT(*)` queries run only when requested.

## Completion

In `.sql` files and in the console: table, view and column names of the
connection (`u.` after `FROM users u` lists the columns of `users`), schemas,
keywords, functions and types. Keywords follow the case you type.

Completion also follows CTEs (including explicit column lists, chained and
recursive CTEs), derived-table aliases, projected `*` / `alias.*`, and aliases
of computed expressions. For example, `WITH counts AS (SELECT author_id,
COUNT(*) AS post_count FROM posts GROUP BY author_id) SELECT c. FROM counts c`
offers `author_id` and `post_count` after `c.`. CTE names are offered after
`FROM` even without a connected database. Nested scopes keep inner aliases from
leaking into the outer query; correlated subqueries can see outer aliases.

Quoted identifiers retain their quotes when accepted, and completion replaces
the whole identifier when the cursor is in its middle. Ambiguous columns are
inserted with a qualifying alias. SELECT aliases are offered in `ORDER BY` and
other clauses supported by the selected engine. Suggestions are suppressed in
comments and string literals. Computed CTE/derived columns should have explicit
aliases: expression names and table-function result types are not inferred from
the server. Completion and catalog diagnostics share the same query scopes.

## Parameters, linting and schema tools

* **Query parameters.** `:name` in a statement (outside strings, comments and
  `::` casts) opens a small form on run; values are bound as escaped literals
  (`NULL`, numbers and `true`/`false` stay bare, everything else is quoted).
* **Lint.** Before a run, the Messages log lists catalog-aware warnings:
  unknown tables (with "did you mean"), unknown `alias.column`, `= NULL`,
  `UPDATE`/`DELETE` without `WHERE`, `INSERT` column/value count mismatches,
  unbalanced quotes and parentheses. Warnings never block a run.
* **Schema tools** (connection context menu): generate DDL for all tables,
  import a CSV into a new table (types are inferred; the `CREATE`/`INSERT`
  script lands in the console for review), and a migration script that turns
  one connection's schema into another's (same engine; `DROP`s come last).
* The core also provides inline-edit `UPDATE` generation keyed on the primary
  key (`ResultEdit`); inline editing is not yet wired to the result grid UI.
  Table browsing uses dedicated SQL paging in `DbCatalog::tablePageSql`.

## Safety

* **Read-only** connections refuse anything but reads (`SELECT`, `SHOW`,
  `EXPLAIN`, `USE`/`SET`, transaction control). Every statement of a batch is
  checked, not only the first.
* **Confirm destructive statements** (default on): `DROP`, `TRUNCATE`, and
  `DELETE`/`UPDATE` without `WHERE` ask first.
* **Colour tags** (green/amber/red …) colour the connection and a strip above
  the console, so production is hard to mistake for a dev database.
* **Passwords are never written to disk.** They live in memory for the session
  (or are read from an environment variable when the connection says so); a
  rejected login is forgotten. In Docker mode the password reaches the client
  through stdin, not through `docker exec` arguments or `ps`; in direct mode it
  is passed through the client's password environment variable.
* Only `connections.json` (without passwords) and `history.json` are stored, in
  the application config folder under `database/`.

## Limits worth knowing

* Query cancellation stops the client process for server engines; the session
  reconnects on the next query (transactions in flight are lost). SQLite uses
  native interruption and a progress callback: cancellation stops the active query
  and skips the remaining statements in the batch. The connection stays usable.
  SQLite may roll back an explicit write transaction when it is interrupted.
* The clients print no column types and no distinction between `NULL` and the
  text `NULL` for SQL Server and MySQL/MariaDB (PostgreSQL uses a sentinel), so
  result values are text; sorting and Insights infer numbers from the text.
* PostgreSQL client meta-commands (`\d`, `\dt`) work; `\c` is used internally
  to switch databases. Multi-line values in the *last* column of a one-column
  SQL Server result are shown as separate rows (a `sqlcmd` limitation).
* The official PostgreSQL image trusts local socket connections, so with the
  Docker transport any password is accepted.

## Architecture

```
App/database/                 (no GUI, unit-tested)
  dbtypes            profiles, results, engine metadata
  sqlstatementsplitter        splitting, classification, safety analysis
  clidialect         psql / mysql / sqlcmd: launch, framing, output parsers
  clisession         persistent client process, markers per statement, cancel
  sqlitesession      native SQLite on a worker thread, bounded reads and interruption
  dbconnection       session + queue + schema cache + read-only guard
  databasemanager    connections, active selection, history
  dbcatalog          catalog queries, schema model, SQL templates
  dbstatistics       database/table allocations and row estimates
  sqlquerycontext    SQL scopes, CTEs, derived columns and visible aliases
  sqlcompletion      query- and schema-aware suggestions
  dbconnectionurl    connection strings (URL, JDBC, ADO.NET, libpq) in and out
  dbconnectiontemplates  connection_templates.json catalog (built-in + user)
  dbprojectdiscovery .env / compose / SQLite detection, password variables
  resultexporter, columnprofiler, dockerdiscovery, connectionstore, queryhistory
App/ui/panels/                databasepanel, dbresultview, dbinsightsview, dbstorageview, sqlconsoleedit
App/ui/dialogs/               connectiondialog, queryhistorydialog
App/ui/mainwindow_database.cpp  dock, menu, status chip, F9 commands, completion provider
App/syntax/sqlsyntaxplugin      SQL highlighting for .sql files
```

**How a statement is run through a client.** Every statement is written to the
client's stdin followed by a unique marker (`\echo`/`\warn` for psql,
`SELECT '…'` + `\! echo … 1>&2` for mysql, `SELECT` + `PRINT` for sqlcmd). The
session collects stdout and stderr separately until the marker shows up on both,
then the dialect parses the text into rows, messages and errors. Adding another
engine that has a scriptable CLI means implementing one `CliDialect`.

## Testing

```
ctest -R "SqlStatementSplitter|DatabaseCore|DatabaseConnections|DatabaseTools|DatabasePanel|DatabaseLive"
```

`DatabaseConnectionsTests` covers connection strings, templates, project
detection, password sources and the TLS flags per client; the connection
dialog itself is tested in `DatabasePanelTests`.

`DatabaseLiveTests` always exercises SQLite. To run the same workflow against
real servers, start containers and point the test at them:

```
docker run -d --name lp-mssql -e ACCEPT_EULA=Y -e MSSQL_SA_PASSWORD='LpTest#2026x' mcr.microsoft.com/mssql/server:2022-latest
docker run -d --name lp-pg    -e POSTGRES_PASSWORD=pgpass postgres:16-alpine
docker run -d --name lp-maria -e MARIADB_ROOT_PASSWORD=mypass mariadb:11
docker exec lp-maria mariadb -uroot -pmypass -e 'CREATE DATABASE lp_live_db'

LIGHTPAD_TEST_MSSQL='docker:lp-mssql:sa:LpTest#2026x' \
LIGHTPAD_TEST_PG='docker:lp-pg:postgres:pgpass' \
LIGHTPAD_TEST_MYSQL='docker:lp-maria:root:mypass' \
ctest -R DatabaseLive --output-on-failure
```

(Lightpad looks for `sqlcmd` in `/opt/mssql-tools18/bin` and `/opt/mssql-tools/bin` inside the container; the 2025 image ships it.)

## AI assistant

For SQL drafts and questions about a schema, see "Databases" in [AI_ASSISTANT.md](AI_ASSISTANT.md).
