#ifndef RUSTSYNTAXPLUGIN_H
#define RUSTSYNTAXPLUGIN_H

#include "basesyntaxplugin.h"
#include "linetokenizer.h"
#include <QVector>

class RustSyntaxPlugin : public BaseSyntaxPlugin, public RustTokenizer {
public:
  QString languageId() const override { return "rust"; }
  QString languageName() const override { return "Rust"; }
  QStringList fileExtensions() const override { return {"rs"}; }

  // The tokenizer does the highlighting.
  QVector<SyntaxRule> syntaxRules() const override { return {}; }
  QStringList keywords() const override;

  QPair<QString, QPair<QString, QString>> commentStyle() const override {
    return {"//", {"/*", "*/"}};
  }

private:
  static QStringList getPrimaryKeywords();
  static QStringList getSecondaryKeywords();
  static QStringList getTertiaryKeywords();
};

#endif
