#include "linetokenizer.h"
#include <QVarLengthArray>

void LineScanner::addComment(int start, int end, bool documentation) {
  if (!documentation) {
    add(start, end, SyntaxTokenKind::Comment);
    return;
  }
  int from = start;
  for (int i = start; i < end; ++i) {
    const QChar c = text[i];
    int stop = i;
    if ((c == '@' || c == '\\') && isWordStart(at(i + 1)) &&
        !isWord(at(i - 1))) {
      stop = wordEnd(i + 1);
    } else if (c == '`') {
      const int close = int(text.indexOf('`', i + 1));
      if (close > i && close < end)
        stop = close + 1;
    } else if (c == '#' && at(i + 1) == ' ') {
      stop = end; // A Markdown heading.
    }
    if (stop > i) {
      add(from, i, SyntaxTokenKind::DocComment);
      add(i, stop, SyntaxTokenKind::DocTag);
      from = stop;
      i = stop - 1;
    }
  }
  add(from, end, SyntaxTokenKind::DocComment);
}

namespace {

using Kind = SyntaxTokenKind;

QSet<QString> setOf(const QStringList &list) {
  return QSet<QString>(list.begin(), list.end());
}

bool isUpperName(QStringView word) {
  bool letter = false;
  for (const QChar c : word) {
    if (c.isLower())
      return false;
    letter = letter || c.isUpper();
  }
  return letter && word.size() > 1;
}

bool isPascalName(QStringView word) {
  if (word.isEmpty() || !word.front().isUpper())
    return false;
  for (const QChar c : word) {
    if (c.isLower())
      return true;
  }
  return false;
}

// Digits, separators, a fraction, an exponent and a suffix.
int numberEnd(const LineScanner &s, int i, QChar separator) {
  const bool based =
      s.at(i) == '0' && QStringLiteral("xXbBoO").contains(s.at(i + 1));
  if (based) {
    i += 2;
    while (s.at(i).isLetterOrNumber() ||
           (s.at(i) == separator && !separator.isNull() &&
            s.at(i + 1).isLetterOrNumber()))
      ++i;
    return i;
  }
  const auto digits = [&]() {
    while (s.at(i).isDigit() || (s.at(i) == separator && !separator.isNull() &&
                                 (s.at(i + 1).isDigit() || separator == '_')))
      ++i;
  };
  digits();
  // Not the range 0..10, nor a method such as 1.max(2).
  if (s.at(i) == '.' && s.at(i + 1) != '.' &&
      !LineScanner::isWordStart(s.at(i + 1))) {
    ++i;
    digits();
  }
  if ((s.at(i) == 'e' || s.at(i) == 'E') &&
      (s.at(i + 1).isDigit() ||
       ((s.at(i + 1) == '+' || s.at(i + 1) == '-') && s.at(i + 2).isDigit()))) {
    i += 2;
    digits();
  }
  return s.wordEnd(i);
}

int escapeEnd(const LineScanner &s, int i) {
  const QChar c = s.at(i + 1);
  int end = i + 2;
  const auto hex = [&s](QChar ch) {
    return ch.isDigit() || QStringLiteral("abcdefABCDEF").contains(ch);
  };
  if (c == 'u' && s.at(end) == '{') {
    while (end < s.size && s.at(end) != '}')
      ++end;
    return qMin(end + 1, s.size);
  }
  const int longest = c == 'x' ? 2 : c == 'u' ? 4 : c == 'U' ? 8 : 0;
  for (int n = 0; n < longest && end < s.size && hex(s.at(end)); ++n)
    ++end;
  if (c >= '0' && c <= '7') {
    for (int n = 0; n < 2 && s.at(end) >= '0' && s.at(end) <= '7'; ++n)
      ++end;
  }
  return qMin(end, s.size);
}

// printf: %-8.2f
int printfEnd(const LineScanner &s, int i) {
  int end = i + 1;
  while (end < s.size && QStringLiteral("-+ #0123456789.*").contains(s.at(end)))
    ++end;
  while (end < s.size && QStringLiteral("hljztL").contains(s.at(end)))
    ++end;
  return end < s.size &&
                 QStringLiteral("diouxXeEfFgGaAcspn").contains(s.at(end))
             ? end + 1
             : i;
}

// {}, {0}, {name:>8.2}. A doubled brace is text.
int bracesEnd(const LineScanner &s, int i) {
  if (s.at(i + 1) == '{')
    return i;
  int end = i + 1;
  while (end < s.size && s.at(end) != '}') {
    const QChar c = s.at(end);
    if (c == '"' || c == '{' || c == ';' || (c.isSpace() && end == i + 1))
      return i;
    ++end;
  }
  return end < s.size ? end + 1 : i;
}

// From the opening quote at `from`. Returns whether it ended on this line.
bool scanString(LineScanner &s, int from, QChar quote, bool placeholders,
                bool percent) {
  int start = from;
  int i = s.pos;
  while (i < s.size) {
    const QChar c = s.text[i];
    if (c == quote) {
      s.add(start, i + 1, Kind::String);
      s.pos = i + 1;
      return true;
    }
    int end = i;
    if (c == '\\')
      end = escapeEnd(s, i);
    else if (placeholders && c == '{')
      end = bracesEnd(s, i);
    else if (percent && c == '%' && s.at(i + 1) != '%')
      end = printfEnd(s, i);
    if (c == '{' && s.at(i + 1) == '{')
      ++i;
    if (end > i) {
      s.add(start, i, Kind::String);
      s.add(i, end, Kind::Escape);
      start = i = end;
    } else {
      ++i;
    }
  }
  s.add(start, s.size, Kind::String);
  s.pos = s.size;
  return false;
}

// A line's state: what is open in the low bits, and its details above.
enum Open {
  None = 0,
  BlockComment,
  DocBlockComment,
  RawString,
  PlainString,
  PreprocessorLine, // The line before ended in a backslash.
  MathInline,
  MathDisplay,
  MathParenthesis,
  MathBracket,
  MathEnvironment,
  Verbatim
};
constexpr int kOpenBits = 4;

int pack(Open open, int detail = 0) { return open | (detail << kOpenBits); }

int nameHash(QStringView name) {
  uint hash = 5381;
  for (const QChar c : name)
    hash = hash * 33 + c.unicode();
  return int(hash & 0x3ffffff);
}

} // namespace

// --- C and C++ ------------------------------------------------------------

CppTokenizer::CppTokenizer(const QStringList &keywords,
                           const QStringList &control,
                           const QStringList &modifiers)
    : m_keywords(setOf(keywords)), m_control(setOf(control)),
      m_modifiers(setOf(modifiers)) {}

int CppTokenizer::tokenize(const QString &line, int state,
                           SyntaxTokens &tokens) const {
  static const QSet<QString> types =
      setOf({"bool", "char", "char8_t", "char16_t", "char32_t", "double",
             "float", "int", "long", "short", "signed", "unsigned", "void",
             "wchar_t", "auto"});
  static const QSet<QString> constants =
      setOf({"true", "false", "nullptr", "NULL"});
  static const QSet<QString> typeIntroducers =
      setOf({"struct", "class", "union", "enum", "concept"});

  LineScanner s(line, tokens);
  bool directive = false;
  int detail = state >> kOpenBits;

  const auto closeRaw = [&]() {
    // `detail` identifies the delimiter.
    for (int i = s.pos; i < s.size; ++i) {
      if (s.text[i] != ')')
        continue;
      const int quote = int(s.text.indexOf('"', i));
      if (quote < 0 || quote - i > 17)
        continue;
      if (nameHash(QStringView(s.text).mid(i + 1, quote - i - 1)) == detail) {
        s.pos = quote + 1;
        return true;
      }
    }
    s.pos = s.size;
    return false;
  };
  const auto closeComment = [&](int start, bool documentation) {
    const int end = int(s.text.indexOf(QLatin1String("*/"), s.pos));
    s.pos = end < 0 ? s.size : end + 2;
    s.addComment(start, s.pos, documentation);
    return end >= 0;
  };

  switch (state & ((1 << kOpenBits) - 1)) {
  case BlockComment:
    if (!closeComment(0, false))
      return state;
    break;
  case DocBlockComment:
    if (!closeComment(0, true))
      return state;
    break;
  case RawString: {
    const bool closed = closeRaw();
    s.add(0, s.pos, Kind::String);
    if (!closed)
      return state;
    break;
  }
  case PlainString:
    if (!scanString(s, 0, '"', false, true))
      return line.endsWith('\\') ? state : 0;
    break;
  case PreprocessorLine:
    directive = true;
    break;
  default:
    break;
  }

  // The declared name comes after "class", with attributes in between.
  bool expectTypeName = false;
  bool expectAlias = false;
  bool typedefLine = false;
  bool typeContext = false; // After new, a cast's '<', or a base's access.
  bool afterNew = false;
  int typedefName = -1;
  const int first = s.skipSpace(s.pos);

  while (!s.atEnd()) {
    const QChar c = s.text[s.pos];
    const int start = s.pos;
    if (c.isSpace()) {
      ++s.pos;
      continue;
    }
    if (c == '/' && s.at(start + 1) == '/') {
      const bool documentation =
          (s.at(start + 2) == '/' && s.at(start + 3) != '/') ||
          s.at(start + 2) == '!';
      s.addComment(start, s.size, documentation);
      s.pos = s.size;
      break;
    }
    if (c == '/' && s.at(start + 1) == '*') {
      const bool documentation =
          (s.at(start + 2) == '*' && s.at(start + 3) != '/') ||
          s.at(start + 2) == '!';
      s.pos += 2;
      if (!closeComment(start, documentation))
        return pack(documentation ? DocBlockComment : BlockComment);
      continue;
    }
    if (c == '#' && start == first) {
      directive = true;
      const int word = s.skipSpace(start + 1);
      const int end = s.wordEnd(word);
      s.add(start, end, Kind::Preprocessor);
      const QStringView name = QStringView(line).mid(word, end - word);
      s.pos = end;
      if (name == QLatin1String("include") ||
          name == QLatin1String("include_next") ||
          name == QLatin1String("import")) {
        const int open = s.skipSpace(end);
        if (s.at(open) == '<') {
          const int close = int(line.indexOf('>', open));
          s.pos = close < 0 ? s.size : close + 1;
          s.add(open, s.pos, Kind::String);
        }
      } else if (name == QLatin1String("define") ||
                 name == QLatin1String("undef") ||
                 name == QLatin1String("ifdef") ||
                 name == QLatin1String("ifndef")) {
        const int macro = s.skipSpace(end);
        s.pos = s.wordEnd(macro);
        s.add(macro, s.pos, Kind::Macro);
      } else if (name == QLatin1String("error") ||
                 name == QLatin1String("warning")) {
        s.add(s.skipSpace(end), s.size, Kind::String);
        s.pos = s.size;
      }
      continue;
    }
    if (c == '"') {
      ++s.pos;
      if (!scanString(s, start, '"', false, true) && line.endsWith('\\'))
        return pack(PlainString);
      continue;
    }
    if (c == '\'') {
      ++s.pos;
      scanString(s, start, '\'', false, false);
      continue;
    }
    if (c.isDigit() || (c == '.' && s.at(start + 1).isDigit())) {
      s.pos = numberEnd(s, start, '\'');
      s.add(start, s.pos, Kind::Number);
      continue;
    }
    if (c == '[' && s.at(start + 1) == '[') {
      const int close = int(line.indexOf(QLatin1String("]]"), start));
      if (close > 0) {
        s.add(start, close + 2, Kind::Attribute);
        s.pos = close + 2;
        continue;
      }
    }
    if (LineScanner::isWordStart(c)) {
      const int end = s.wordEnd(start);
      const QStringView view = QStringView(line).mid(start, end - start);
      const QString word = view.toString();
      s.pos = end;

      if (s.at(end) == '"' && (word == "R" || word == "u8R" || word == "uR" ||
                               word == "UR" || word == "LR")) {
        const int open = int(line.indexOf('(', end));
        if (open > 0 && open - end <= 17) {
          detail = nameHash(QStringView(line).mid(end + 1, open - end - 1));
          s.pos = open + 1;
          const bool closed = closeRaw();
          s.add(start, s.pos, Kind::String);
          if (!closed)
            return pack(RawString, detail);
          continue;
        }
      }
      if ((s.at(end) == '"' || s.at(end) == '\'') &&
          (word == "L" || word == "u8" || word == "u" || word == "U")) {
        const QChar quote = s.at(end);
        s.pos = end + 1;
        scanString(s, start, quote, false, true);
        continue;
      }

      const int next = s.skipSpace(end);
      const QChar follow = s.at(next);
      const bool scoped = follow == ':' && s.at(next + 1) == ':';
      int before = start - 1;
      while (before >= 0 && line[before].isSpace())
        --before;
      const bool member = (s.at(before) == '.' && s.at(before - 1) != '.') ||
                          (s.at(before) == '>' && s.at(before - 1) == '-');
      const bool qualified = s.at(before) == ':' && s.at(before - 1) == ':';

      if (!member && constants.contains(word)) {
        s.add(start, end, Kind::Constant);
      } else if (!member &&
                 (types.contains(word) || m_keywords.contains(word) ||
                  m_control.contains(word) ||
                  (m_modifiers.contains(word) &&
                   (follow.isNull() || follow == '{' || follow == ';' ||
                    follow == ':' || follow == '=' || follow == 'o' ||
                    follow == 'f' || follow == ',')))) {
        s.add(start, end,
              types.contains(word)        ? Kind::BuiltinType
              : m_keywords.contains(word) ? Kind::Keyword
              : m_control.contains(word)  ? Kind::ControlKeyword
                                          : Kind::Modifier);
        if (typeIntroducers.contains(word))
          expectTypeName = true;
        else if (word == "using")
          expectAlias = true;
        else if (word == "typedef")
          typedefLine = true;
        afterNew = word == "new";
        typeContext = afterNew || word.endsWith("_cast") || word == "public" ||
                      word == "protected" || word == "private" ||
                      word == "typename";
        if (word == "alignas" && follow == '(') {
          const int close = int(line.indexOf(')', next));
          if (close > 0) {
            const int value = s.skipSpace(next + 1);
            if (s.at(value).isDigit())
              s.add(value, numberEnd(s, value, '\''), Kind::Number);
            s.pos = close + 1;
          }
        }
        continue;
      } else if (expectTypeName && isUpperName(view) &&
                 LineScanner::isWordStart(follow) &&
                 !QStringView(line).mid(next).startsWith(
                     QLatin1String("final"))) {
        s.add(start, end, Kind::Macro); // class EXPORT Name
      } else if (expectTypeName && !scoped) {
        s.add(start, end, Kind::TypeDefinition);
        expectTypeName = false;
      } else if (expectAlias && follow == '=' && s.at(next + 1) != '=') {
        s.add(start, end, Kind::TypeDefinition);
      } else if (scoped) {
        s.add(start, end, isPascalName(view) ? Kind::Type : Kind::Namespace);
        continue; // The context carries over to the last part.
      } else if (typeContext) {
        s.add(start, end, Kind::Type);
      } else if (follow == '(') {
        // "Type name(" and "Type::name(" define or declare.
        const bool upper = isUpperName(view);
        const bool operatorBefore = LineScanner::isWord(s.at(before)) ||
                                    s.at(before) == '*' ||
                                    s.at(before) == '&' || s.at(before) == '~';
        const bool definition = !member && operatorBefore && before >= first &&
                                !tokens.isEmpty() &&
                                tokens.last().kind != Kind::ControlKeyword &&
                                tokens.last().kind != Kind::Operator;
        s.add(start, end,
              upper && !member ? Kind::Macro
              : definition     ? Kind::FunctionDefinition
                               : Kind::Function);
      } else if (member) {
        s.add(start, end, Kind::Member);
      } else if (isUpperName(view) ||
                 (view.size() > 1 && view[0] == 'k' && view[1].isUpper())) {
        s.add(start, end, Kind::Constant);
      } else {
        // A type before a name: "Type name;", "Type *name =", "Type<".
        const bool typeLike = isPascalName(view) || word.endsWith("_t");
        int name = next;
        while (s.at(name) == '*' || s.at(name) == '&')
          ++name;
        const bool indirect = name > next;
        name = s.skipSpace(name);
        if (QStringView(line).mid(name).startsWith(QLatin1String("const ")))
          name = s.skipSpace(name + 5);
        const int nameEnd = s.wordEnd(name);
        const QChar after = s.at(s.skipSpace(nameEnd));
        const bool declares =
            nameEnd > name && LineScanner::isWordStart(s.at(name)) &&
            QStringLiteral(";=,()[{}:").contains(after) && !after.isNull();
        if ((declares && (!indirect || typeLike)) ||
            (typeLike && (follow == '<' || follow == '{' || qualified ||
                          s.at(before) == '<')) ||
            (qualified && word.endsWith("_t")))
          s.add(start, end, Kind::Type);
        else
          s.add(start, end, Kind::Identifier);
      }
      if (typedefLine)
        typedefName = int(tokens.size()) - 1;
      expectAlias = false;
      typeContext = false;
      continue;
    }

    // Punctuation.
    if (c == '{' || c == ';' || c == ':' || c == '(')
      expectTypeName = false;
    if (typeContext && !(c == '<' && !afterNew) && c != ':')
      typeContext = false;
    if (typedefLine && c == ';' && typedefName >= 0)
      tokens[typedefName].kind = Kind::TypeDefinition;
    if (QStringLiteral("+-*/%&|^~!=<>?").contains(c)) {
      int end = start + 1;
      while (end < s.size && end - start < 3 &&
             QStringLiteral("+-*/%&|^~!=<>").contains(s.text[end]) &&
             !(s.text[end] == '/' &&
               (s.at(end + 1) == '/' || s.at(end + 1) == '*')))
        ++end;
      s.add(start, end, Kind::Operator);
      s.pos = end;
      continue;
    }
    if (c == ':' && s.at(start + 1) == ':') {
      s.add(start, start + 2, Kind::Operator);
      s.pos += 2;
      continue;
    }
    ++s.pos;
  }
  return directive && line.endsWith('\\') ? pack(PreprocessorLine) : 0;
}

// --- Rust -----------------------------------------------------------------

int RustTokenizer::tokenize(const QString &line, int state,
                            SyntaxTokens &tokens) const {
  static const QSet<QString> keywords = setOf(
      {"as",     "async",  "const", "crate", "dyn",    "enum", "extern", "fn",
       "impl",   "in",     "let",   "mod",   "move",   "mut",  "pub",    "ref",
       "static", "struct", "trait", "type",  "unsafe", "use",  "where"});
  static const QSet<QString> control =
      setOf({"await", "break", "continue", "else", "for", "if", "loop", "match",
             "return", "while", "yield"});
  static const QSet<QString> own = setOf({"self", "super"});
  static const QSet<QString> types = setOf(
      {"bool", "char", "f32", "f64", "i8", "i16", "i32", "i64", "i128", "isize",
       "str", "u8", "u16", "u32", "u64", "u128", "usize", "Self"});
  static const QSet<QString> constants =
      setOf({"true", "false", "None", "Some", "Ok", "Err"});
  static const QSet<QString> typeIntroducers =
      setOf({"struct", "enum", "trait", "type", "union"});

  LineScanner s(line, tokens);
  int detail = state >> kOpenBits; // Nesting depth, or the number of '#'.

  const auto closeComment = [&](int start, bool documentation) {
    while (s.pos < s.size && detail > 0) {
      if (s.startsWith(QLatin1String("/*"))) {
        ++detail;
        s.pos += 2;
      } else if (s.startsWith(QLatin1String("*/"))) {
        --detail;
        s.pos += 2;
      } else {
        ++s.pos;
      }
    }
    s.addComment(start, s.pos, documentation);
    return detail == 0;
  };
  const auto closeRaw = [&](int start) {
    const QString end = '"' + QString(detail, '#');
    const int at = int(line.indexOf(end, s.pos));
    s.pos = at < 0 ? s.size : at + int(end.size());
    s.add(start, s.pos, Kind::String);
    return at >= 0;
  };

  switch (state & ((1 << kOpenBits) - 1)) {
  case BlockComment:
    if (!closeComment(0, false))
      return pack(BlockComment, detail);
    break;
  case DocBlockComment:
    if (!closeComment(0, true))
      return pack(DocBlockComment, detail);
    break;
  case RawString:
    if (!closeRaw(0))
      return state;
    break;
  case PlainString:
    if (!scanString(s, 0, '"', true, false))
      return state;
    break;
  default:
    break;
  }

  bool expectTypeName = false;
  bool expectFunction = false;
  while (!s.atEnd()) {
    const QChar c = s.text[s.pos];
    const int start = s.pos;
    if (c.isSpace()) {
      ++s.pos;
      continue;
    }
    if (c == '/' && s.at(start + 1) == '/') {
      const bool documentation =
          (s.at(start + 2) == '/' && s.at(start + 3) != '/') ||
          s.at(start + 2) == '!';
      s.addComment(start, s.size, documentation);
      break;
    }
    if (c == '/' && s.at(start + 1) == '*') {
      const bool documentation =
          (s.at(start + 2) == '*' && s.at(start + 3) != '/') ||
          s.at(start + 2) == '!';
      s.pos += 2;
      detail = 1;
      if (!closeComment(start, documentation))
        return pack(documentation ? DocBlockComment : BlockComment, detail);
      continue;
    }
    if (c == '#' && (s.at(start + 1) == '[' ||
                     (s.at(start + 1) == '!' && s.at(start + 2) == '['))) {
      int depth = 0;
      int end = start;
      int from = start;
      while (end < s.size) {
        if (s.text[end] == '"') {
          s.add(from, end, Kind::Attribute);
          s.pos = end + 1;
          scanString(s, end, '"', false, false);
          from = end = s.pos;
          continue;
        }
        if (s.text[end] == '[')
          ++depth;
        else if (s.text[end] == ']' && --depth == 0) {
          ++end;
          break;
        }
        ++end;
      }
      s.add(from, end, Kind::Attribute);
      s.pos = end;
      continue;
    }
    if (c == '"') {
      ++s.pos;
      if (!scanString(s, start, '"', true, false))
        return pack(PlainString);
      continue;
    }
    if (c == '\'') {
      // 'a' and '\n' are characters, 'a and 'static are lifetimes.
      if (s.at(start + 1) == '\\' || s.at(start + 2) == '\'' ||
          (s.at(start + 1).isHighSurrogate() && s.at(start + 3) == '\'')) {
        ++s.pos;
        if (s.at(start + 1) == '\'')
          ++s.pos;
        scanString(s, start, '\'', false, false);
        continue;
      }
      s.pos = qMax(start + 1, s.wordEnd(start + 1));
      s.add(start, s.pos, Kind::Lifetime);
      continue;
    }
    if (c.isDigit()) {
      s.pos = numberEnd(s, start, '_');
      s.add(start, s.pos, Kind::Number);
      continue;
    }
    if (LineScanner::isWordStart(c)) {
      const int end = s.wordEnd(start);
      const QStringView view = QStringView(line).mid(start, end - start);
      const QString word = view.toString();
      s.pos = end;

      if (word == "r" || word == "br" || word == "cr") {
        int hashes = 0;
        while (s.at(end + hashes) == '#')
          ++hashes;
        if (s.at(end + hashes) == '"') {
          detail = hashes;
          s.pos = end + hashes + 1;
          if (!closeRaw(start))
            return pack(RawString, detail);
          continue;
        }
        if (hashes == 1 && LineScanner::isWordStart(s.at(end + 1))) {
          s.pos = s.wordEnd(end + 1); // r#type
          s.add(start, s.pos, Kind::Identifier);
          continue;
        }
      }
      if ((word == "b" || word == "c") && s.at(end) == '"') {
        s.pos = end + 1;
        if (!scanString(s, start, '"', false, false))
          return pack(PlainString);
        continue;
      }
      if (word == "b" && s.at(end) == '\'') {
        s.pos = end + 1;
        scanString(s, start, '\'', false, false);
        continue;
      }

      const int next = s.skipSpace(end);
      const QChar follow = s.at(next);
      const bool member = s.at(start - 1) == '.' && s.at(start - 2) != '.';
      const bool scoped = follow == ':' && s.at(next + 1) == ':';

      if (member && word == "await") {
        s.add(start, end, Kind::ControlKeyword);
      } else if (member) {
        // Also collect::<Vec<_>>().
        s.add(start, end,
              follow == '(' || scoped ? Kind::Function : Kind::Member);
      } else if (expectFunction) {
        s.add(start, end, Kind::FunctionDefinition);
        expectFunction = false;
      } else if (keywords.contains(word) || control.contains(word)) {
        s.add(start, end,
              keywords.contains(word) ? Kind::Keyword : Kind::ControlKeyword);
        expectTypeName = typeIntroducers.contains(word);
        expectFunction = word == "fn" && follow != '(';
        continue;
      } else if (own.contains(word)) {
        s.add(start, end, Kind::Modifier);
      } else if (expectTypeName) {
        s.add(start, end, Kind::TypeDefinition);
      } else if (types.contains(word)) {
        s.add(start, end, Kind::BuiltinType);
      } else if (constants.contains(word)) {
        s.add(start, end, Kind::Constant);
      } else if (s.at(end) == '!' && s.at(end + 1) != '=') {
        s.pos = end + 1;
        s.add(start, s.pos, Kind::Macro);
        if (word == "macro_rules") {
          const int name = s.skipSpace(s.pos);
          s.pos = s.wordEnd(name);
          s.add(name, s.pos, Kind::Macro);
        }
      } else if (isUpperName(view)) {
        s.add(start, end, Kind::Constant);
      } else if (isPascalName(view) ||
                 (view.size() == 1 && view.front().isUpper())) {
        s.add(start, end, Kind::Type);
      } else if (scoped) {
        s.add(start, end, Kind::Namespace);
      } else if (follow == '(') {
        s.add(start, end, Kind::Function);
      } else {
        s.add(start, end, Kind::Identifier);
      }
      expectTypeName = false;
      continue;
    }
    if (QStringLiteral("+-*/%&|^!=<>?@").contains(c) ||
        (c == '.' && s.at(start + 1) == '.')) {
      int end = start + 1;
      while (end < s.size && end - start < 3 &&
             QStringLiteral("+-*/%&|^!=<>.").contains(s.text[end]) &&
             !(s.text[end] == '/' &&
               (s.at(end + 1) == '/' || s.at(end + 1) == '*')))
        ++end;
      s.add(start, end, Kind::Operator);
      s.pos = end;
      continue;
    }
    if (c == ':' && s.at(start + 1) == ':') {
      s.add(start, start + 2, Kind::Operator);
      s.pos += 2;
      continue;
    }
    ++s.pos;
  }
  return 0;
}

// --- LaTeX ----------------------------------------------------------------

int LatexTokenizer::tokenize(const QString &line, int state,
                             SyntaxTokens &tokens) const {
  static const QSet<QString> sections =
      setOf({"part", "chapter", "section", "subsection", "subsubsection",
             "paragraph", "subparagraph", "title", "frametitle"});
  static const QSet<QString> references = setOf({"label",
                                                 "ref",
                                                 "eqref",
                                                 "pageref",
                                                 "autoref",
                                                 "cref",
                                                 "Cref",
                                                 "nameref",
                                                 "vref",
                                                 "cite",
                                                 "citep",
                                                 "citet",
                                                 "citealp",
                                                 "citealt",
                                                 "citeauthor",
                                                 "citeyear",
                                                 "nocite",
                                                 "textcite",
                                                 "parencite",
                                                 "autocite",
                                                 "footcite",
                                                 "bibliography",
                                                 "bibliographystyle",
                                                 "addbibresource",
                                                 "hyperref"});
  static const QSet<QString> files =
      setOf({"usepackage", "RequirePackage", "documentclass", "input",
             "include", "includeonly", "includegraphics", "graphicspath", "url",
             "href", "path", "lstinputlisting", "subfile"});
  static const QSet<QString> definitions = setOf(
      {"newcommand", "renewcommand", "providecommand", "newenvironment",
       "renewenvironment", "DeclareMathOperator", "def", "let", "edef", "gdef",
       "newtheorem", "NewDocumentCommand", "DeclarePairedDelimiter"});
  static const QSet<QString> mathEnvironments =
      setOf({"equation", "align", "gather", "multline", "flalign", "alignat",
             "eqnarray", "math", "displaymath", "dmath"});
  static const QSet<QString> verbatims =
      setOf({"verbatim", "Verbatim", "lstlisting", "minted", "comment",
             "filecontents"});

  LineScanner s(line, tokens);
  Open open = Open(state & ((1 << kOpenBits) - 1));
  const int detail = state >> kOpenBits;
  int environment = detail;

  if (open == Verbatim) {
    const int end = int(line.indexOf(QLatin1String("\\end{")));
    const int close = end < 0 ? -1 : int(line.indexOf('}', end));
    if (close < 0 ||
        nameHash(QStringView(line).mid(end + 5, close - end - 5)) != detail) {
      s.add(0, s.size, Kind::String);
      return state;
    }
    s.add(0, end, Kind::String);
    s.pos = end;
    open = None;
  }

  // Where the brace group that starts at `from` ends; -1 if not on this line.
  const auto groupEnd = [&](int from) {
    int depth = 0;
    for (int i = from; i < s.size; ++i) {
      const QChar c = s.text[i];
      if (c == '\\')
        ++i;
      else if (c == '{')
        ++depth;
      else if (c == '}' && --depth == 0)
        return i;
    }
    return -1;
  };
  // Text up to `styleEnd` belongs to a heading, \textbf or \emph.
  struct Style {
    int end;
    Kind kind;
  };
  QVarLengthArray<Style, 4> styles; // Innermost last.
  int plain = -1;                   // Start of text that has no token yet.
  const auto flush = [&](int until) {
    if (plain >= 0 && until > plain) {
      if (open != None)
        s.add(plain, until, Kind::Math);
      else if (!styles.isEmpty())
        s.add(plain, until, styles.last().kind);
    }
    plain = -1;
  };

  while (!s.atEnd()) {
    const QChar c = s.text[s.pos];
    const int start = s.pos;
    while (!styles.isEmpty() && start >= styles.last().end) {
      flush(start);
      styles.removeLast();
    }
    if (c == '%') {
      flush(start);
      s.add(start, s.size, Kind::Comment);
      s.pos = s.size;
      break;
    }
    if (c == '$') {
      flush(start);
      const bool two = s.at(start + 1) == '$' && open != MathInline;
      s.pos += two ? 2 : 1;
      s.add(start, s.pos, Kind::MathDelimiter);
      if (open == None)
        open = two ? MathDisplay : MathInline;
      else if (open == MathInline || open == MathDisplay)
        open = None;
      continue;
    }
    if (c == '\\') {
      flush(start);
      const QChar mark = s.at(start + 1);
      if (!mark.isLetter() && mark != '@') {
        s.pos = qMin(start + 2, s.size);
        const bool begins = mark == '(' || mark == '[';
        if (begins || mark == ')' || mark == ']') {
          s.add(start, s.pos, Kind::MathDelimiter);
          if (begins && open == None)
            open = mark == '(' ? MathParenthesis : MathBracket;
          else if ((mark == ')' && open == MathParenthesis) ||
                   (mark == ']' && open == MathBracket))
            open = None;
        } else {
          s.add(start, s.pos, Kind::Escape);
        }
        continue;
      }
      int end = start + 1;
      while (s.at(end).isLetter() || s.at(end) == '@')
        ++end;
      const QString name = line.mid(start + 1, end - start - 1);
      if (s.at(end) == '*')
        ++end;
      s.pos = end;

      if (name == "begin" || name == "end") {
        const int brace = s.skipSpace(end);
        const int close =
            s.at(brace) == '{' ? int(line.indexOf('}', brace)) : -1;
        s.add(start, end, Kind::ControlKeyword);
        if (close < 0)
          continue;
        const QStringView full =
            QStringView(line).mid(brace + 1, close - brace - 1);
        s.add(brace + 1, close, Kind::Type);
        s.pos = close + 1;
        QString base = full.toString();
        if (base.endsWith('*'))
          base.chop(1);
        if (name == "end") {
          if (open == MathEnvironment && nameHash(full) == environment)
            open = None;
        } else if (open == None && mathEnvironments.contains(base)) {
          open = MathEnvironment;
          environment = nameHash(full);
        } else if (verbatims.contains(base)) {
          const QString ending = "\\end{" + full.toString() + '}';
          const int there = int(line.indexOf(ending, s.pos));
          s.add(s.pos, there < 0 ? s.size : there, Kind::String);
          if (there < 0)
            return pack(Verbatim, nameHash(full));
          s.pos = there;
        }
        continue;
      }
      if (name == "verb" || name == "lstinline") {
        s.add(start, end, Kind::Function);
        const QChar delimiter = s.at(end);
        const int close =
            delimiter.isNull()
                ? -1
                : int(line.indexOf(delimiter == '{' ? QChar('}') : delimiter,
                                   end + 1));
        if (close > 0) {
          s.add(end, close + 1, Kind::String);
          s.pos = close + 1;
        }
        continue;
      }
      if (open != None) {
        s.add(start, end, Kind::MathCommand);
        // Words inside maths.
        if (name == "text" || name == "mbox" || name == "label" ||
            name == "tag" || name == "eqref") {
          const int brace = s.skipSpace(end);
          const int close = s.at(brace) == '{' ? groupEnd(brace) : -1;
          if (close > 0) {
            s.add(brace + 1, close,
                  name == "text" || name == "mbox" ? Kind::String : Kind::Link);
            s.pos = close;
          }
        }
        continue;
      }

      const bool reference = references.contains(name);
      const bool file = files.contains(name);
      const bool section = sections.contains(name);
      s.add(start, end,
            section                      ? Kind::Keyword
            : file                       ? Kind::Preprocessor
            : definitions.contains(name) ? Kind::Keyword
            : name == "item"             ? Kind::ControlKeyword
                                         : Kind::Function);
      int brace = s.skipSpace(end);
      if ((reference || file || section) && s.at(brace) == '[') {
        // Options, such as [width=0.8\textwidth].
        const int close = int(line.indexOf(']', brace));
        if (close > 0) {
          for (int i = brace + 1; i < close;) {
            const int from = i;
            if (s.text[i] == '\\') {
              i = qMin(close, s.wordEnd(i + 1));
              s.add(from, i, Kind::Function);
            } else if (s.text[i].isDigit()) {
              i = qMin(close, numberEnd(s, i, QChar()));
              s.add(from, i, Kind::Number);
            } else if (LineScanner::isWordStart(s.text[i])) {
              i = s.wordEnd(i);
              s.add(from, i, Kind::Member);
            } else {
              ++i;
            }
          }
          s.pos = close + 1;
          brace = s.skipSpace(close + 1);
        }
      }
      if (s.at(brace) == '{') {
        const int close = groupEnd(brace);
        if (reference || file) {
          const int until = close < 0 ? s.size : close;
          s.add(brace + 1, until, reference ? Kind::Link : Kind::String);
          s.pos = until;
        } else if (section || name == "textbf" || name == "emph" ||
                   name == "textit") {
          s.pos = brace + 1;
          styles.append({close < 0 ? s.size : close, section ? Kind::Heading
                                                     : name == "textbf"
                                                         ? Kind::Strong
                                                         : Kind::Emphasis});
        }
      }
      continue;
    }
    if (open == None && c == '@' && s.skipSpace(0) == start) {
      // A BibTeX entry: @article{key,
      const int end = s.wordEnd(start + 1);
      const int brace = s.skipSpace(end);
      if (end > start + 1 && s.at(brace) == '{') {
        s.add(start, end, Kind::Keyword);
        int close = brace + 1;
        while (close < s.size && s.text[close] != ',' && s.text[close] != '}')
          ++close;
        s.add(brace + 1, close, Kind::TypeDefinition);
        s.pos = close;
        continue;
      }
    }
    if (open == None && s.skipSpace(0) == start && c.isLetter()) {
      // A BibTeX field: author = {
      const int end = s.wordEnd(start);
      const int equals = s.skipSpace(end);
      const QChar value = s.at(s.skipSpace(equals + 1));
      if (s.at(equals) == '=' &&
          (value == '{' || value == '"' || value.isDigit())) {
        s.add(start, end, Kind::Member);
        s.pos = end;
        continue;
      }
    }
    if (open != None && c.isDigit()) {
      flush(start);
      s.pos = numberEnd(s, start, QChar());
      s.add(start, s.pos, Kind::Number);
      continue;
    }
    const bool mathOperator =
        open != None && QStringLiteral("+-*/=<>^_&|").contains(c);
    if (mathOperator || c == '&' || c == '~' || c == '#') {
      flush(start);
      s.pos = start + 1;
      if (c == '#')
        s.pos = s.wordEnd(s.pos);
      s.add(start, s.pos, c == '#' ? Kind::Constant : Kind::Operator);
      continue;
    }
    if (c == '{' || c == '}') {
      flush(start);
      ++s.pos;
      continue;
    }
    if (plain < 0)
      plain = start;
    ++s.pos;
  }
  flush(s.size);
  return open == None ? 0
                      : pack(open, open == MathEnvironment ? environment : 0);
}
