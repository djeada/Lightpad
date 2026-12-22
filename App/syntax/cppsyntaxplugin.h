#ifndef CPPSYNTAXPLUGIN_H
#define CPPSYNTAXPLUGIN_H

#include "basesyntaxplugin.h"
#include "linetokenizer.h"
#include <QVector>

class CppSyntaxPlugin : public BaseSyntaxPlugin, public CppTokenizer {
public:
  CppSyntaxPlugin();
  QString languageId() const override { return "cpp"; }
  QString languageName() const override { return "C++"; }
  QStringList fileExtensions() const override {
    return {"cpp", "cc", "cxx", "c", "h", "hpp", "hxx"};
  }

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
