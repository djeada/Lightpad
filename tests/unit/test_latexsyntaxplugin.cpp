#include "syntax/latexsyntaxplugin.h"
#include "syntax/syntaxpluginregistry.h"
#include <QRegularExpression>
#include <QtTest/QtTest>
#include <memory>

class TestLatexSyntaxPlugin : public QObject {
  Q_OBJECT

private slots:
  void testPluginMetadata();
  void testFileExtensions();
  void testCommentStyle();
  void testKeywordsNotEmpty();
  void testKeywordsContainCommands();
  void testKeywordsContainEnvironments();
  void testRegistryIntegration();
};

void TestLatexSyntaxPlugin::testPluginMetadata() {
  LatexSyntaxPlugin plugin;
  QCOMPARE(plugin.languageId(), QString("latex"));
  QCOMPARE(plugin.languageName(), QString("LaTeX"));

  auto meta = plugin.metadata();
  QCOMPARE(meta.id, QString("latex"));
  QCOMPARE(meta.name, QString("LaTeX"));
  QCOMPARE(meta.category, QString("syntax"));
  QVERIFY(plugin.isLoaded());
}

void TestLatexSyntaxPlugin::testFileExtensions() {
  LatexSyntaxPlugin plugin;
  QStringList exts = plugin.fileExtensions();

  QVERIFY(exts.contains("tex"));
  QVERIFY(exts.contains("sty"));
  QVERIFY(exts.contains("cls"));
  QVERIFY(exts.contains("bib"));
  QVERIFY(exts.contains("dtx"));
  QVERIFY(exts.contains("ins"));
  QVERIFY(exts.contains("ltx"));
}

void TestLatexSyntaxPlugin::testCommentStyle() {
  LatexSyntaxPlugin plugin;
  auto style = plugin.commentStyle();
  QCOMPARE(style.first, QString("%"));
  QCOMPARE(style.second.first, QString(""));
  QCOMPARE(style.second.second, QString(""));
}

void TestLatexSyntaxPlugin::testKeywordsNotEmpty() {
  LatexSyntaxPlugin plugin;
  QStringList keywords = plugin.keywords();
  QVERIFY(!keywords.isEmpty());
  QVERIFY(keywords.size() > 50);
}

void TestLatexSyntaxPlugin::testKeywordsContainCommands() {
  LatexSyntaxPlugin plugin;
  QStringList keywords = plugin.keywords();

  QVERIFY(keywords.contains("\\section"));
  QVERIFY(keywords.contains("\\subsection"));
  QVERIFY(keywords.contains("\\frac"));
  QVERIFY(keywords.contains("\\alpha"));
  QVERIFY(keywords.contains("\\textbf"));
  QVERIFY(keywords.contains("\\usepackage"));
  QVERIFY(keywords.contains("\\documentclass"));
  QVERIFY(keywords.contains("\\ref"));
  QVERIFY(keywords.contains("\\cite"));
  QVERIFY(keywords.contains("\\label"));
  QVERIFY(keywords.contains("\\maketitle"));
  QVERIFY(keywords.contains("\\tableofcontents"));
}

void TestLatexSyntaxPlugin::testKeywordsContainEnvironments() {
  LatexSyntaxPlugin plugin;
  QStringList keywords = plugin.keywords();

  QVERIFY(keywords.contains("\\begin{document}"));
  QVERIFY(keywords.contains("\\end{document}"));
  QVERIFY(keywords.contains("\\begin{figure}"));
  QVERIFY(keywords.contains("\\end{figure}"));
  QVERIFY(keywords.contains("\\begin{equation}"));
  QVERIFY(keywords.contains("\\end{equation}"));
  QVERIFY(keywords.contains("\\begin{align}"));
  QVERIFY(keywords.contains("\\end{align}"));
  QVERIFY(keywords.contains("\\begin{itemize}"));
  QVERIFY(keywords.contains("\\end{itemize}"));
  QVERIFY(keywords.contains("\\begin{tikzpicture}"));
}

void TestLatexSyntaxPlugin::testRegistryIntegration() {
  auto &registry = SyntaxPluginRegistry::instance();
  registry.clear();

  registry.registerPlugin(std::make_unique<LatexSyntaxPlugin>());

  QVERIFY(registry.isLanguageSupported("latex"));
  QVERIFY(registry.isExtensionSupported("tex"));
  QVERIFY(registry.isExtensionSupported("bib"));
  QVERIFY(registry.isExtensionSupported("sty"));
  QVERIFY(registry.isExtensionSupported("cls"));

  ISyntaxPlugin *plugin = registry.getPluginByExtension("tex");
  QVERIFY(plugin != nullptr);
  QCOMPARE(plugin->languageId(), QString("latex"));

  ISyntaxPlugin *bibPlugin = registry.getPluginByExtension("bib");
  QVERIFY(bibPlugin != nullptr);
  QCOMPARE(bibPlugin->languageId(), QString("latex"));

  registry.clear();
}

QTEST_MAIN(TestLatexSyntaxPlugin)
#include "test_latexsyntaxplugin.moc"
