#include "cppsyntaxplugin.h"

QStringList CppSyntaxPlugin::getPrimaryKeywords() {
  return {"alignas",   "auto",      "bool",     "char",      "char8_t",
          "char16_t",  "char32_t",  "class",    "const",     "consteval",
          "constexpr", "constinit", "decltype", "double",    "enum",
          "explicit",  "export",    "extern",   "float",     "inline",
          "int",       "long",      "mutable",  "namespace", "register",
          "short",     "signed",    "sizeof",   "static",    "struct",
          "typedef",   "typename",  "union",    "unsigned",  "void",
          "volatile",  "wchar_t"};
}

QStringList CppSyntaxPlugin::getSecondaryKeywords() {
  return {"and",        "and_eq",       "asm",
          "bitand",     "bitor",        "break",
          "case",       "catch",        "compl",
          "const_cast", "continue",     "default",
          "delete",     "do",           "dynamic_cast",
          "else",       "for",          "friend",
          "goto",       "if",           "new",
          "not",        "not_eq",       "operator",
          "or",         "or_eq",        "private",
          "protected",  "public",       "reinterpret_cast",
          "return",     "static_cast",  "switch",
          "template",   "this",         "throw",
          "try",        "using",        "virtual",
          "while",      "xor",          "xor_eq",
          "concept",    "requires",     "co_await",
          "co_return",  "co_yield",     "nullptr",
          "noexcept",   "thread_local", "static_assert",
          "alignof",    "typeid"};
}

QStringList CppSyntaxPlugin::getTertiaryKeywords() {
  return {"true", "false", "NULL", "override", "final"};
}

CppSyntaxPlugin::CppSyntaxPlugin()
    : CppTokenizer(getPrimaryKeywords(), getSecondaryKeywords(),
                   getTertiaryKeywords()) {}

QStringList CppSyntaxPlugin::keywords() const {
  QStringList all;
  all << getPrimaryKeywords() << getSecondaryKeywords()
      << getTertiaryKeywords();
  return all;
}
