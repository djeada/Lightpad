#include "sqlstatementsplitter.h"

#include <QRegularExpression>
#include <QSet>

namespace {

bool isIdentStart(QChar c) { return c.isLetter() || c == '_' || c == '@'; }
bool isIdentChar(QChar c) {
  return c.isLetterOrNumber() || c == '_' || c == '$';
}

QString wordAt(const QString &s, int i) {
  int j = i;
  while (j < s.size() && isIdentChar(s[j])) {
    ++j;
  }
  return s.mid(i, j - i);
}

QString nextWord(const QString &s, int i) {
  const int n = s.size();
  while (i < n) {
    if (s[i].isSpace()) {
      ++i;
    } else if (i + 1 < n && s[i] == '-' && s[i + 1] == '-') {
      while (i < n && s[i] != '\n') {
        ++i;
      }
    } else if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') {
      const int close = s.indexOf(QLatin1String("*/"), i + 2);
      i = close < 0 ? n : close + 2;
    } else {
      break;
    }
  }
  if (i < n && isIdentStart(s[i])) {
    return wordAt(s, i);
  }
  return {};
}

int dollarTagLength(const QString &s, int i) {
  if (s[i] != '$') {
    return 0;
  }
  int j = i + 1;
  while (j < s.size() && (s[j].isLetterOrNumber() || s[j] == '_')) {
    ++j;
  }
  if (j < s.size() && s[j] == '$') {

    if (j > i + 1 && s[i + 1].isDigit()) {
      return 0;
    }
    return j - i + 1;
  }
  return 0;
}

bool lineIsGo(const QString &line, int *repeat = nullptr) {
  static const QRegularExpression re(
      QStringLiteral("^\\s*GO(?:\\s+(\\d+))?\\s*(?:--.*)?$"),
      QRegularExpression::CaseInsensitiveOption);
  const auto m = re.match(line);
  if (!m.hasMatch()) {
    return false;
  }
  if (repeat) {
    *repeat = m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
  }
  return true;
}

bool hasExecutableContent(const QString &text) {
  return !SqlStatementSplitter::stripComments(text).trimmed().isEmpty();
}

QVector<SqlStatement> splitStatements(const QString &script, DbEngine engine,
                                      bool keepBatches);

// What a statement holds that the server takes as several.
QVector<SqlStatement> statementsInside(const QString &statement,
                                       DbEngine engine) {
  static const QRegularExpression definition(
      QStringLiteral("^\\s*(CREATE|ALTER)\\b"),
      QRegularExpression::CaseInsensitiveOption);
  if ((engine != DbEngine::SqlServer && engine != DbEngine::MySql) ||
      definition.match(statement).hasMatch())
    return {};
  const auto parts = splitStatements(statement, engine, false);
  return parts.size() > 1 ? parts : QVector<SqlStatement>();
}

// Variables end with the batch, so statements that share some run as one.
// `batch` holds everything between two GO lines.
QVector<SqlStatement> joinBatch(const QVector<SqlStatement> &batch,
                                const QString &script) {
  static const QRegularExpression declares(
      QStringLiteral("\\bDECLARE\\s+@"),
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression module(
      QStringLiteral("^\\s*(?:CREATE(?:\\s+OR\\s+ALTER)?|ALTER)\\s+"
                     "(?:(PROC|PROCEDURE|TRIGGER)|FUNCTION|VIEW)\\b"),
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression block(
      QStringLiteral("\\bBEGIN\\b"), QRegularExpression::CaseInsensitiveOption);

  QVector<SqlStatement> result;
  qsizetype runStart = 0; // index into batch
  bool runDeclares = false;
  const auto endRun = [&](qsizetype end) {
    if (runDeclares && end - runStart > 1) {
      SqlStatement whole = batch.at(runStart);
      whole.end = batch.at(end - 1).end;
      whole.text = script.mid(whole.start, whole.end - whole.start).trimmed();
      result.append(whole);
    } else {
      result += batch.mid(runStart, end - runStart);
    }
    runStart = end;
    runDeclares = false;
  };
  for (qsizetype i = 0; i < batch.size(); ++i) {
    const QString text = SqlStatementSplitter::stripComments(batch.at(i).text);
    const auto definition = module.match(text);
    if (definition.hasMatch()) {
      endRun(i);
      runDeclares = declares.match(text).hasMatch();
      // A body without BEGIN and END goes on to the end of the batch.
      if (runDeclares && definition.hasCaptured(1) &&
          !block.match(text).hasMatch()) {
        endRun(batch.size());
        return result;
      }
      endRun(i + 1);
    } else {
      runDeclares = runDeclares || declares.match(text).hasMatch();
    }
  }
  endRun(batch.size());
  return result;
}

} // namespace

QString SqlStatementSplitter::stripComments(const QString &sql) {
  QString out;
  out.reserve(sql.size());
  const int n = sql.size();
  int i = 0;
  while (i < n) {
    const QChar c = sql[i];
    if (c == '\'' || c == '"' || c == '`') {
      const QChar q = c;
      out += c;
      ++i;
      while (i < n) {
        out += sql[i];
        if (sql[i] == q) {
          if (i + 1 < n && sql[i + 1] == q) {
            out += sql[i + 1];
            i += 2;
            continue;
          }
          ++i;
          break;
        }
        ++i;
      }
      continue;
    }
    if (c == '-' && i + 1 < n && sql[i + 1] == '-') {
      while (i < n && sql[i] != '\n') {
        ++i;
      }
      continue;
    }
    if (c == '/' && i + 1 < n && sql[i + 1] == '*') {
      const int close = sql.indexOf(QLatin1String("*/"), i + 2);
      i = close < 0 ? n : close + 2;
      out += ' ';
      continue;
    }
    out += c;
    ++i;
  }
  return out;
}

QString SqlStatementSplitter::unfinishedPart(const QString &statement,
                                             DbEngine engine) {
  const QString text = statement.trimmed();
  if (engine == DbEngine::PostgreSql && text.startsWith('\\')) {
    return {}; // a psql command
  }
  const int n = text.size();
  int parentheses = 0;
  int i = 0;
  while (i < n) {
    const QChar c = text[i];
    const QChar next = i + 1 < n ? text[i + 1] : QChar();
    if ((c == '-' && next == '-') || (c == '#' && engine == DbEngine::MySql)) {
      const int eol = text.indexOf('\n', i);
      i = eol < 0 ? n : eol;
      continue;
    }
    if (c == '/' && next == '*') {
      const bool nested =
          engine == DbEngine::PostgreSql || engine == DbEngine::SqlServer;
      int depth = 1;
      i += 2;
      while (i < n && depth > 0) {
        const QStringView two = QStringView(text).mid(i, 2);
        if (two == QLatin1String("*/")) {
          --depth;
          i += 2;
        } else if (nested && two == QLatin1String("/*")) {
          ++depth;
          i += 2;
        } else {
          ++i;
        }
      }
      if (depth > 0) {
        return QStringLiteral("a comment (/*)");
      }
      continue;
    }
    if (c == '\'' || c == '"' || (c == '`' && engine == DbEngine::MySql) ||
        (c == '[' && engine == DbEngine::SqlServer)) {
      const QChar close = c == '[' ? QChar(']') : c;
      const bool escapeString = engine == DbEngine::PostgreSql && c == '\'' &&
                                i > 0 && text[i - 1].toUpper() == 'E' &&
                                (i == 1 || !isIdentChar(text[i - 2]));
      const bool backslash =
          escapeString || (engine == DbEngine::MySql && c != '`');
      bool closed = false;
      for (++i; i < n && !closed; ++i) {
        if (backslash && text[i] == '\\') {
          ++i;
        } else if (text[i] == close) {
          if (i + 1 < n && text[i + 1] == close) {
            ++i;
          } else {
            closed = true;
          }
        }
      }
      if (!closed) {
        return QStringLiteral("a quote (%1)").arg(c);
      }
      continue;
    }
    if (c == '$' && engine == DbEngine::PostgreSql &&
        (i == 0 || !isIdentChar(text[i - 1]))) {
      const int length = dollarTagLength(text, i);
      if (length > 0) {
        const QString tag = text.mid(i, length);
        const int close = text.indexOf(tag, i + length);
        if (close < 0) {
          return QStringLiteral("a quote (%1)").arg(tag);
        }
        i = close + length;
        continue;
      }
    }
    if (c == '(') {
      ++parentheses;
    } else if (c == ')' && parentheses > 0) {
      --parentheses;
    }
    ++i;
  }
  // The other clients send it, and the server says what is wrong.
  if (parentheses > 0 && engine == DbEngine::PostgreSql) {
    return QStringLiteral("a parenthesis");
  }
  return {};
}

QVector<SqlStatement> SqlStatementSplitter::split(const QString &script,
                                                  DbEngine engine) {
  return splitStatements(script, engine, true);
}

namespace {

QVector<SqlStatement> splitStatements(const QString &script, DbEngine engine,
                                      bool keepBatches) {
  QVector<SqlStatement> result;
  const int n = script.size();

  int stmtStart = -1;
  int depth = 0;
  bool trackBlocks = engine == DbEngine::SqlServer;
  int wordIndex = 0;
  QString firstWords;
  int line = 0;
  int stmtLine = 0;
  int batchStart = 0; // index into result
  QString delimiter = QStringLiteral(";");

  auto finishBatch = [&]() {
    if (keepBatches && engine == DbEngine::SqlServer &&
        result.size() - batchStart > 1) {
      const auto batch = joinBatch(result.mid(batchStart), script);
      result.resize(batchStart);
      result += batch;
    }
    batchStart = result.size();
  };

  auto flush = [&](int endExclusive, int terminatorEnd) {
    if (stmtStart < 0) {
      return;
    }
    QString text = script.mid(stmtStart, endExclusive - stmtStart).trimmed();
    if (hasExecutableContent(text)) {
      SqlStatement st;
      st.text = text;
      st.start = stmtStart;
      st.end = terminatorEnd;
      st.line = stmtLine;
      result.append(st);
    }
    stmtStart = -1;
    depth = 0;
    wordIndex = 0;
    firstWords.clear();
    trackBlocks = engine == DbEngine::SqlServer;
  };

  auto beginStatement = [&](int at) {
    if (stmtStart < 0) {
      stmtStart = at;
      stmtLine = line;
    }
  };

  int i = 0;
  bool atLineStart = true;
  while (i < n) {
    const QChar c = script[i];

    if (atLineStart && engine == DbEngine::SqlServer) {

      int eol = script.indexOf('\n', i);
      if (eol < 0) {
        eol = n;
      }
      const QString lineText = script.mid(i, eol - i);
      int repeat = 1;
      if (lineIsGo(lineText, &repeat)) {
        flush(i, i);
        finishBatch();
        i = eol;
        atLineStart = false;
        continue;
      }
    }
    if (atLineStart && engine == DbEngine::MySql) {
      // A command of the mysql client, which never reaches the server.
      static const QRegularExpression command(
          QStringLiteral("\\G[ \\t]*DELIMITER[ \\t]+(\\S+)[^\\n]*"),
          QRegularExpression::CaseInsensitiveOption);
      const auto m = command.match(script, i);
      if (m.hasMatch()) {
        flush(i, i);
        delimiter = m.captured(1);
        i = m.capturedEnd();
        continue;
      }
    }
    atLineStart = false;

    if (c == '\n') {
      ++line;
      atLineStart = true;
      ++i;
      continue;
    }
    if (c.isSpace()) {
      ++i;
      continue;
    }

    if (c == '-' && i + 1 < n && script[i + 1] == '-') {
      beginStatement(i);
      while (i < n && script[i] != '\n') {
        ++i;
      }
      continue;
    }
    if (c == '#' && engine == DbEngine::MySql) {
      beginStatement(i);
      while (i < n && script[i] != '\n') {
        ++i;
      }
      continue;
    }
    if (c == '/' && i + 1 < n && script[i + 1] == '*') {
      beginStatement(i);
      int nest = 1;
      int j = i + 2;
      const bool nested =
          engine == DbEngine::PostgreSql || engine == DbEngine::SqlServer;
      while (j < n && nest > 0) {
        if (script[j] == '\n') {
          ++line;
        }
        if (nested && script[j] == '/' && j + 1 < n && script[j + 1] == '*') {
          ++nest;
          j += 2;
        } else if (script[j] == '*' && j + 1 < n && script[j + 1] == '/') {
          --nest;
          j += 2;
        } else {
          ++j;
        }
      }
      i = j;
      continue;
    }

    beginStatement(i);

    if (c == '\'' || c == '"' || c == '`' ||
        (c == '[' && engine == DbEngine::SqlServer)) {
      const QChar close = c == '[' ? QChar(']') : c;
      const bool backslash =
          engine == DbEngine::MySql && (c == '\'' || c == '"');
      int j = i + 1;
      while (j < n) {
        if (script[j] == '\n') {
          ++line;
        }
        if (backslash && script[j] == '\\' && j + 1 < n) {
          j += 2;
          continue;
        }
        if (script[j] == close) {
          if (j + 1 < n && script[j + 1] == close) {
            j += 2;
            continue;
          }
          ++j;
          break;
        }
        ++j;
      }
      i = j;
      continue;
    }

    if (c == '$' && engine == DbEngine::PostgreSql) {
      const int tagLen = dollarTagLength(script, i);
      if (tagLen > 0) {
        const QString tag = script.mid(i, tagLen);
        int close = script.indexOf(tag, i + tagLen);
        int j = close < 0 ? n : close + tagLen;
        for (int k = i; k < j; ++k) {
          if (script[k] == '\n') {
            ++line;
          }
        }
        i = j;
        continue;
      }
    }

    if (QStringView(script).mid(i, delimiter.size()) == delimiter) {
      if (depth <= 0 || delimiter != QLatin1String(";")) {
        flush(i, i + delimiter.size());
      }
      i += delimiter.size();
      continue;
    }

    if (isIdentStart(c)) {
      QString word = wordAt(script, i);
      // A delimiter such as $$ can follow a word directly.
      if (const auto at = word.indexOf(delimiter); at > 0)
        word.truncate(at);
      const QString upper = word.toUpper();
      if (wordIndex < 6) {
        firstWords += upper + QLatin1Char(' ');
      }
      ++wordIndex;
      if (engine == DbEngine::Sqlite && wordIndex <= 6 &&
          firstWords.contains(QLatin1String("TRIGGER"))) {
        trackBlocks = true;
      }
      if (engine == DbEngine::MySql && wordIndex <= 6 &&
          firstWords.startsWith(QLatin1String("CREATE ")) &&
          (upper == QLatin1String("PROCEDURE") ||
           upper == QLatin1String("FUNCTION") ||
           upper == QLatin1String("TRIGGER") ||
           upper == QLatin1String("EVENT"))) {
        trackBlocks = true;
      }
      if (trackBlocks) {
        if (upper == QLatin1String("BEGIN")) {
          const QString next = nextWord(script, i + word.size()).toUpper();
          const bool transaction = next == QLatin1String("TRAN") ||
                                   next == QLatin1String("TRANSACTION") ||
                                   next == QLatin1String("DISTRIBUTED") ||
                                   next == QLatin1String("WORK") ||
                                   next == QLatin1String("DEFERRED") ||
                                   next == QLatin1String("IMMEDIATE") ||
                                   next == QLatin1String("EXCLUSIVE");
          if (!(transaction && wordIndex == 1)) {
            ++depth;
          }
        } else if (upper == QLatin1String("CASE")) {
          ++depth;
        } else if (upper == QLatin1String("END") && depth > 0) {
          // END IF and the like close what was not counted.
          static const QSet<QString> uncounted = {"IF", "LOOP", "WHILE",
                                                  "REPEAT"};
          const QString next = nextWord(script, i + word.size()).toUpper();
          if (engine != DbEngine::MySql || !uncounted.contains(next)) {
            --depth;
          }
          if (engine == DbEngine::MySql && next == QLatin1String("CASE")) {
            // The CASE of END CASE opens nothing.
            i = script.indexOf(next, i + word.size(), Qt::CaseInsensitive) +
                next.size();
            continue;
          }
        }
      }
      i += qMax<int>(1, word.size());
      continue;
    }

    ++i;
  }
  flush(n, n);
  finishBatch();
  return result;
}

} // namespace

SqlStatement SqlStatementSplitter::statementAt(const QString &script,
                                               int offset, DbEngine engine) {
  const QVector<SqlStatement> all = split(script, engine);
  if (all.isEmpty()) {
    return {};
  }
  const SqlStatement *before = nullptr;
  for (const SqlStatement &st : all) {
    if (offset >= st.start && offset <= st.end) {
      return st;
    }
    if (st.end <= offset) {
      before = &st;
    } else if (offset < st.start) {
      return before ? *before : st;
    }
  }
  return before ? *before : all.first();
}

static QString withoutStrings(QString sql) {
  // Repeating a group for every character fails on a long string.
  static const QRegularExpression strings(
      QStringLiteral("'[^']*(?:''[^']*)*'"));
  return sql.replace(strings, QStringLiteral("''"));
}

static SqlStatementKind classifyFirst(const QString &clean);

SqlStatementKind SqlStatementSplitter::classify(const QString &statement,
                                                DbEngine engine) {
  const QString clean = stripComments(statement).trimmed();
  const SqlStatementKind kind = classifyFirst(clean);
  const auto parts = statementsInside(clean, engine);
  for (const SqlStatement &part : parts) {
    const SqlStatementKind inner = classify(part.text, engine);
    if (!isReadOnly(inner))
      return inner;
  }
  if (engine == DbEngine::SqlServer) {
    // Its statements need no semicolon between them, and these words are
    // reserved, so any of them outside quotes does what it says.
    static const QRegularExpression names(
        QStringLiteral("\\[[^\\]]*\\]|\"[^\"]*\""));
    static const QRegularExpression writes(
        QStringLiteral("(?<![\\w@#$.])(?:(INSERT|UPDATE|DELETE|"
                       "MERGE(?!\\s+(?:JOIN|UNION)\\b))|(EXEC|EXECUTE)|"
                       "TRUNCATE|DROP|ALTER|CREATE|GRANT|REVOKE|DENY)"
                       "(?![\\w@#$])"),
        QRegularExpression::CaseInsensitiveOption);
    const bool declaration =
        clean.startsWith(QLatin1String("DECLARE"), Qt::CaseInsensitive);
    if (declaration || isReadOnly(kind)) {
      const auto match =
          writes.match(withoutStrings(clean).replace(names, " "));
      if (match.hasCaptured(1))
        return SqlStatementKind::Dml;
      if (match.hasCaptured(2))
        return SqlStatementKind::Call;
      if (match.hasMatch())
        return SqlStatementKind::Ddl;
      if (declaration)
        return SqlStatementKind::Session;
    }
  }
  return !parts.isEmpty() && kind == SqlStatementKind::Select
             ? SqlStatementKind::Session
             : kind;
}

static SqlStatementKind classifyFirst(const QString &clean) {
  if (clean.isEmpty()) {
    return SqlStatementKind::Empty;
  }
  int i = 0;
  while (i < clean.size() && (clean[i] == '(' || clean[i].isSpace())) {
    ++i;
  }
  const QString first = wordAt(clean, i).toUpper();
  const QString noStrings = withoutStrings(clean);

  static const QStringList dml = {"INSERT", "UPDATE",  "DELETE",
                                  "MERGE",  "REPLACE", "UPSERT",
                                  "COPY",   "LOAD",    "BULK"};
  static const QStringList ddl = {"CREATE", "ALTER",   "DROP",    "TRUNCATE",
                                  "RENAME", "GRANT",   "REVOKE",  "COMMENT",
                                  "VACUUM", "REINDEX", "ANALYZE", "ATTACH",
                                  "DETACH", "CLUSTER", "REFRESH", "DENY"};
  static const QStringList txn = {"BEGIN",     "COMMIT",  "ROLLBACK", "START",
                                  "SAVEPOINT", "RELEASE", "END",      "ABORT"};
  static const QStringList show = {"SHOW", "DESCRIBE", "DESC", "PRAGMA",
                                   "HELP"};
  static const QStringList call = {"EXEC", "EXECUTE", "CALL", "DO"};

  if (first == QLatin1String("SELECT") || first == QLatin1String("VALUES") ||
      first == QLatin1String("TABLE")) {

    static const QRegularExpression into(
        QStringLiteral("\\bINTO\\s+(?!@)[#\\[\"`\\w]"),
        QRegularExpression::CaseInsensitiveOption);
    if (into.match(noStrings).hasMatch() &&
        !noStrings.contains(QRegularExpression(
            QStringLiteral("\\bINTO\\s+(OUTFILE|DUMPFILE)\\b"),
            QRegularExpression::CaseInsensitiveOption))) {
      return SqlStatementKind::Ddl;
    }
    return SqlStatementKind::Select;
  }
  if (first == QLatin1String("WITH")) {
    static const QRegularExpression writes(
        QStringLiteral("\\b(INSERT|UPDATE|DELETE|MERGE)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return writes.match(noStrings).hasMatch() ? SqlStatementKind::Dml
                                              : SqlStatementKind::Select;
  }
  if (first == QLatin1String("EXPLAIN")) {
    static const QRegularExpression analyze(
        QStringLiteral("^EXPLAIN\\s*(\\(|ANALYZE)"),
        QRegularExpression::CaseInsensitiveOption);
    return analyze.match(clean).hasMatch() ? SqlStatementKind::Call
                                           : SqlStatementKind::Explain;
  }
  if (dml.contains(first)) {
    return SqlStatementKind::Dml;
  }
  if (ddl.contains(first)) {
    return SqlStatementKind::Ddl;
  }
  if (txn.contains(first)) {
    return SqlStatementKind::Transaction;
  }
  if (first == QLatin1String("PRAGMA") && clean.contains(QLatin1Char('='))) {
    return SqlStatementKind::Other;
  }
  if (show.contains(first)) {
    return SqlStatementKind::Show;
  }
  if (first == QLatin1String("USE") || first == QLatin1String("SET")) {
    return SqlStatementKind::Session;
  }
  if (call.contains(first)) {
    return SqlStatementKind::Call;
  }
  return SqlStatementKind::Other;
}

bool SqlStatementSplitter::isReadOnly(SqlStatementKind kind) {
  switch (kind) {
  case SqlStatementKind::Empty:
  case SqlStatementKind::Select:
  case SqlStatementKind::Explain:
  case SqlStatementKind::Show:
  case SqlStatementKind::Transaction:
  case SqlStatementKind::Session:
    return true;
  case SqlStatementKind::Dml:
  case SqlStatementKind::Ddl:
  case SqlStatementKind::Call:
  case SqlStatementKind::Other:
    break;
  }
  return false;
}

QString SqlStatementSplitter::destructiveWarning(const QString &statement,
                                                 DbEngine engine) {
  const QString clean = stripComments(statement).trimmed();
  for (const SqlStatement &part : statementsInside(clean, engine)) {
    const QString warning = destructiveWarning(part.text, engine);
    if (!warning.isEmpty())
      return warning;
  }
  const QString first = wordAt(clean, 0).toUpper();
  if (first == QLatin1String("DROP")) {
    return QStringLiteral("DROP permanently removes an object and its data.");
  }
  if (first == QLatin1String("TRUNCATE")) {
    return QStringLiteral("TRUNCATE removes every row from the table.");
  }
  if (first == QLatin1String("DELETE") || first == QLatin1String("UPDATE")) {
    static const QRegularExpression where(
        QStringLiteral("\\bWHERE\\b"),
        QRegularExpression::CaseInsensitiveOption);
    if (!where.match(withoutStrings(clean)).hasMatch()) {
      return QStringLiteral("%1 without a WHERE clause affects every row in "
                            "the table.")
          .arg(first);
    }
  }
  return {};
}

QString SqlStatementSplitter::connectionDirective(const QString &script) {
  static const QRegularExpression re(
      QStringLiteral("^\\s*--\\s*connection\\s*:\\s*(.+?)\\s*$"),
      QRegularExpression::CaseInsensitiveOption);
  const QStringList lines = script.left(2048).split('\n');
  for (int i = 0; i < lines.size() && i < 5; ++i) {
    const auto m = re.match(lines[i]);
    if (m.hasMatch()) {
      return m.captured(1);
    }
    if (!lines[i].trimmed().isEmpty() && !lines[i].trimmed().startsWith("--")) {
      break;
    }
  }
  return {};
}
