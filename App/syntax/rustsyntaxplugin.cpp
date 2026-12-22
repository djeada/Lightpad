#include "rustsyntaxplugin.h"

QStringList RustSyntaxPlugin::getPrimaryKeywords() {
  return {"as",     "async",  "await", "break",  "const",  "continue", "crate",
          "dyn",    "else",   "enum",  "extern", "false",  "fn",       "for",
          "if",     "impl",   "in",    "let",    "loop",   "match",    "mod",
          "move",   "mut",    "pub",   "ref",    "return", "self",     "Self",
          "static", "struct", "super", "trait",  "true",   "type",     "unsafe",
          "use",    "where",  "while"};
}

QStringList RustSyntaxPlugin::getSecondaryKeywords() {
  return {"bool",  "char",  "f32",    "f64",    "i8",     "i16", "i32", "i64",
          "i128",  "isize", "str",    "u8",     "u16",    "u32", "u64", "u128",
          "usize", "Box",   "Option", "Result", "String", "Vec"};
}

QStringList RustSyntaxPlugin::getTertiaryKeywords() {
  return {"Some",      "None",         "Ok",    "Err",          "println",
          "print",     "format",       "panic", "assert",       "assert_eq",
          "assert_ne", "debug_assert", "todo",  "unimplemented"};
}

QStringList RustSyntaxPlugin::keywords() const {
  QStringList all;
  all << getPrimaryKeywords() << getSecondaryKeywords()
      << getTertiaryKeywords();
  return all;
}
