#include "airedactor.h"

#include <QRegularExpression>
#include <QVector>

namespace {

struct Pattern {
  QRegularExpression expression;
  // Group with the secret; the rest of the match is kept.
  int group;
};

const QVector<Pattern> &patterns() {
  using RE = QRegularExpression;
  static const QVector<Pattern> list{
      {RE(QStringLiteral("-----BEGIN [A-Z ]*PRIVATE KEY-----"
                         "([\\s\\S]*?)(?:-----END|\\z)")),
       1},
      {RE(QStringLiteral("\\b((?:AKIA|ASIA)[0-9A-Z]{16})\\b")), 1},
      {RE(QStringLiteral("\\b(gh[pousr]_[A-Za-z0-9]{30,}|"
                         "github_pat_[A-Za-z0-9_]{30,}|"
                         "glpat-[A-Za-z0-9_-]{16,}|"
                         "xox[abprs]-[A-Za-z0-9-]{10,}|"
                         "sk-[A-Za-z0-9_-]{20,}|"
                         "AIza[0-9A-Za-z_-]{30,})")),
       1},
      {RE(QStringLiteral("\\b(eyJ[A-Za-z0-9_-]{10,}\\.[A-Za-z0-9_-]{10,}\\."
                         "[A-Za-z0-9_-]{5,})")),
       1},
      {RE(QStringLiteral("\\bBearer\\s+([A-Za-z0-9._~+/=-]{16,})"),
          RE::CaseInsensitiveOption),
       1},
      // scheme://user:password@host
      {RE(QStringLiteral("\\b[a-z][a-z0-9+.-]*://[^\\s:/@\"']+:"
                         "([^\\s@/\"']+)@"),
          RE::CaseInsensitiveOption),
       1},
      // password = "value", "api_key": "value". Only quoted literals, so
      // that code such as password = readPassword() stays intact.
      {RE(QStringLiteral(
              "(?:password|passwd|passphrase|secret|api[_-]?key|"
              "access[_-]?key|private[_-]?key|auth[_-]?token|access[_-]?token|"
              "client[_-]?secret)[\"']?\\s*(?:=|:|=>|:=)\\s*"
              "[\"']([^\"'\\s]{6,})[\"']"),
          RE::CaseInsensitiveOption),
       1},
      // PASSWORD=value, as in environment dumps.
      {RE(QStringLiteral("^\\s*(?:export\\s+)?[A-Z][A-Z0-9_]*"
                         "(?:PASSWORD|SECRET|TOKEN|API_KEY|ACCESS_KEY)"
                         "[A-Z0-9_]*=([^\\s\"'$(]{6,})\\s*$"),
          RE::MultilineOption),
       1},
  };
  return list;
}

} // namespace

QString AiRedactor::redact(const QString &text, int *count) {
  QString result = text;
  int replaced = 0;
  for (const Pattern &pattern : patterns()) {
    QString next;
    qsizetype copied = 0;
    auto matches = pattern.expression.globalMatch(result);
    while (matches.hasNext()) {
      const auto match = matches.next();
      const qsizetype start = match.capturedStart(pattern.group);
      if (start < copied || match.captured(pattern.group) == Marker)
        continue;
      next += QStringView(result).mid(copied, start - copied);
      next += Marker;
      copied = match.capturedEnd(pattern.group);
      ++replaced;
    }
    if (copied > 0)
      result = next + result.mid(copied);
  }
  if (count)
    *count = replaced;
  return result;
}

bool AiRedactor::isSensitiveName(const QString &name) {
  static const QRegularExpression expression(
      QStringLiteral("pass(?:word|wd|phrase|code)?(?:$|[^a-z])|passw|secret|"
                     "token|credential|api_?key|private_?key|access_?key|"
                     "auth_?key|cookie|session_?id|\\bpin\\b|cvv|ssn"),
      QRegularExpression::CaseInsensitiveOption);
  return expression.match(name).hasMatch();
}

QString AiRedactor::stripControls(const QString &text) {
  static const QRegularExpression escapes(
      QStringLiteral("\\x1b(?:\\[[0-?]*[ -/]*[@-~]|\\][^\\x07\\x1b]*"
                     "(?:\\x07|\\x1b\\\\)?|[@-Z\\\\-_])"));
  QString result = text;
  result.remove(escapes);
  result.replace(QLatin1String("\r\n"), QLatin1String("\n"));
  result.removeIf([](QChar ch) {
    return (ch.unicode() < 32 && ch != '\n' && ch != '\t') ||
           ch.unicode() == 127;
  });
  return result;
}
