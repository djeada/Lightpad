#include "ui/glyphfallback.h"
#include <QApplication>

#include <QStandardPaths>

#include "smoketest.h"
#include "syntax/bazelsyntaxplugin.h"
#include "syntax/cmakesyntaxplugin.h"
#include "syntax/cppsyntaxplugin.h"
#include "syntax/csssyntaxplugin.h"
#include "syntax/dockerfilesyntaxplugin.h"
#include "syntax/glslsyntaxplugin.h"
#include "syntax/gosyntaxplugin.h"
#include "syntax/hlslsyntaxplugin.h"
#include "syntax/htmlsyntaxplugin.h"
#include "syntax/javascriptsyntaxplugin.h"
#include "syntax/javasyntaxplugin.h"
#include "syntax/jsonsyntaxplugin.h"
#include "syntax/latexsyntaxplugin.h"
#include "syntax/makesyntaxplugin.h"
#include "syntax/markdownsyntaxplugin.h"
#include "syntax/mesonsyntaxplugin.h"
#include "syntax/metalsyntaxplugin.h"
#include "syntax/ninjasyntaxplugin.h"
#include "syntax/pythonsyntaxplugin.h"
#include "syntax/rustsyntaxplugin.h"
#include "syntax/shellsyntaxplugin.h"
#include "syntax/sqlsyntaxplugin.h"
#include "syntax/syntaxpluginregistry.h"
#include "syntax/typescriptsyntaxplugin.h"
#include "syntax/wgslsyntaxplugin.h"
#include "syntax/yamlsyntaxplugin.h"
#include "ui/mainwindow.h"
#include "ui/widgets/hacker/hackerstyle.h"
#include <cstdio>
#include <cstring>
#include <memory>

void registerBuiltInSyntaxPlugins() {
  auto &registry = SyntaxPluginRegistry::instance();

  registry.registerPlugin(std::make_unique<BazelSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<CppSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<CssSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<DockerfileSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<GoSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<HtmlSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<JavaScriptSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<JavaSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<JsonSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<LatexSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<MakeSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<MarkdownSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<MesonSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<NinjaSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<CMakeSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<PythonSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<GlslSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<HlslSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<MetalSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<RustSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<ShellSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<SqlSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<TypeScriptSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<WgslSyntaxPlugin>());
  registry.registerPlugin(std::make_unique<YamlSyntaxPlugin>());
}

int main(int argv, char **args) {
  // Before anything needs a display or reads settings.
  if (argv == 2 && std::strcmp(args[1], "--version") == 0) {
    std::printf("Lightpad %s\n", LIGHTPAD_VERSION);
    return 0;
  }
  // An exact match, so that a file can have any name.
  const bool smokeTest = argv == 5 &&
                         std::strcmp(args[1], "--smoke-test") == 0 &&
                         std::strcmp(args[3], "--model-server") == 0;
  // The user's settings stay out of it.
  if (smokeTest)
    QStandardPaths::setTestModeEnabled(true);

  QApplication app(argv, args);
  app.setApplicationName("Lightpad");
  app.setOrganizationName("Lightpad");
  app.setApplicationVersion(LIGHTPAD_VERSION);
  app.setWindowIcon(QIcon(":/resources/icons/app.png"));
  app.setStyle(new HackerStyle());
  app.installEventFilter(new GlyphFallback(&app));

  registerBuiltInSyntaxPlugins();

  MainWindow w;

  if (smokeTest) {
    const QStringList arguments = app.arguments();
    return SmokeTest(w, arguments[2], QUrl(arguments[4])).run();
  }

  QStringList arguments = app.arguments();
  if (arguments.size() > 1) {
    w.openPathsFromCommandLine(arguments.mid(1));
  }

  return app.exec();
}
