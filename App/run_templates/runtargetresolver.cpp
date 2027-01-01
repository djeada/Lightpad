#include "runtargetresolver.h"

#include "../build/cmakeproject.h"
#include "../language/languagecatalog.h"
#include "../latex/latexbuild.h"
#include "../latex/latextools.h"
#include "../python/pythonbackendproject.h"
#include "../python/pythonprojectenvironment.h"
#include "runtemplatemanager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace {

bool isCMakeListsFile(const QString &filePath) {
  return QFileInfo(filePath).fileName().compare(
             QStringLiteral("CMakeLists.txt"), Qt::CaseInsensitive) == 0;
}

bool isHeaderFile(const QString &filePath) {
  static const QSet<QString> headerSuffixes = {
      QStringLiteral("h"),   QStringLiteral("hpp"), QStringLiteral("hh"),
      QStringLiteral("hxx"), QStringLiteral("h++"), QStringLiteral("inl"),
      QStringLiteral("ipp")};
  return headerSuffixes.contains(QFileInfo(filePath).suffix().toLower());
}

const CMakeTargetInfo *findTarget(const QList<CMakeTargetInfo> &targets,
                                  const QString &name) {
  if (name.isEmpty()) {
    return nullptr;
  }
  for (const CMakeTargetInfo &target : targets) {
    if (target.name == name) {
      return &target;
    }
  }
  return nullptr;
}

bool looksLikeStructuredTestRun(const QString &templateId,
                                const QString &commandLine) {
  if (templateId == QLatin1String("cpp_cmake_ctest") ||
      templateId == QLatin1String("cpp_make_test")) {
    return true;
  }
  static const QRegularExpression ctestCommand(
      QStringLiteral(R"re((^|[\s;&|("'/\\])ctest(\.exe)?($|[\s;&|)"']))re"),
      QRegularExpression::CaseInsensitiveOption);
  return ctestCommand.match(commandLine).hasMatch();
}

// A CMake executable replaces the file's run template, but the arguments,
// environment and working directory configured for the file still apply.
void applyAssignmentToExecutable(RunTarget &target) {
  const FileTemplateAssignment assignment =
      RunTemplateManager::instance().getAssignmentForFile(target.filePath);
  target.arguments.clear();
  for (const QString &argument : assignment.customArgs) {
    target.arguments << RunTemplateManager::substituteVariables(
        argument, target.filePath);
  }
  if (assignment.workingDirectory.trimmed().isEmpty()) {
    target.workingDirectory = target.program.isEmpty()
                                  ? target.cmakeRoot
                                  : QFileInfo(target.program).absolutePath();
  }
}

} // namespace

QString RunTarget::displayName() const {
  switch (kind) {
  case Kind::PythonBackend:
    return templateName;
  case Kind::CMakeExecutable:
    if (!cmakeTargetName.isEmpty()) {
      return cmakeTargetName;
    }
    break;
  case Kind::None:
  case Kind::Template:
  case Kind::Pytest:
  case Kind::CTest:
    break;
  }

  if (!filePath.isEmpty()) {
    return QFileInfo(filePath).fileName();
  }
  return QString();
}

QString RunTarget::targetPath() const {
  if (kind == Kind::CMakeExecutable && !program.isEmpty()) {
    return program;
  }
  return filePath;
}

QString RunTarget::commandLine() const {
  if (program.isEmpty()) {
    return QString();
  }
  QStringList parts;
  parts.reserve(arguments.size() + 1);
  parts << PythonProjectEnvironment::quoteForDisplay(program);
  for (const QString &argument : arguments) {
    parts << PythonProjectEnvironment::quoteForDisplay(argument);
  }
  return parts.join(QLatin1Char(' '));
}

QString RunTarget::rationale() const {
  switch (kind) {
  case Kind::None:
    return unavailableReason;
  case Kind::PythonBackend:
    return QCoreApplication::translate(
        "RunTarget", "Starts the project web server using its Python "
                     "environment, .env and import directory.");
  case Kind::Pytest:
    return QCoreApplication::translate(
        "RunTarget", "Runs pytest and reports results in the Tests panel.");
  case Kind::Template:
    return templateName.isEmpty()
               ? QCoreApplication::translate("RunTarget",
                                             "Runs the open file directly.")
               : QCoreApplication::translate("RunTarget",
                                             "Run template \"%1\" for %2.")
                     .arg(templateName, QFileInfo(filePath).fileName());
  case Kind::CMakeExecutable:
    if (needsTargetChoice) {
      return QCoreApplication::translate(
                 "RunTarget",
                 "%1 declares several executables and none of them lists %2, "
                 "so Run asks which target to build.")
          .arg(QDir(cmakeRoot).dirName(), QFileInfo(filePath).fileName());
    }
    if (ownedByCMakeTarget) {
      return QCoreApplication::translate(
                 "RunTarget",
                 "%1 belongs to the CMake target \"%2\", so Run builds and "
                 "launches that binary instead of compiling the file alone.")
          .arg(QFileInfo(filePath).fileName(), cmakeTargetName);
    }
    return QCoreApplication::translate(
               "RunTarget",
               "No CMake target lists %1, so Run falls back to the chosen "
               "target \"%2\". Pick another one, or a run template, from the "
               "Run menu.")
        .arg(QFileInfo(filePath).fileName(), cmakeTargetName);
  case Kind::CTest:
    return QCoreApplication::translate(
               "RunTarget",
               "Run template \"%1\" is a test run, so results open in the "
               "Tests panel.")
        .arg(templateName.isEmpty() ? templateId : templateName);
  }
  return QString();
}

bool RunTargetResolver::isOverridableTemplate(const QString &templateId) {
  static const QSet<QString> overridable = {QString(),
                                            QStringLiteral("cpp_gcc"),
                                            QStringLiteral("cpp_clang"),
                                            QStringLiteral("cpp_debug"),
                                            QStringLiteral("c_gcc"),
                                            QStringLiteral("c_clang"),
                                            QStringLiteral("cmake_build")};
  return overridable.contains(templateId.trimmed());
}

QString RunTargetResolver::cmakeRootFor(const QString &filePath,
                                        const QString &projectRoot) {
  const QFileInfo fileInfo(filePath);

  if (isCMakeListsFile(filePath)) {
    return fileInfo.absolutePath();
  }

  const QString searchRoot =
      projectRoot.isEmpty() ? fileInfo.absolutePath() : projectRoot;
  QString outerRoot = CMakeProject::findProjectRoot(searchRoot);
  if (outerRoot.isEmpty()) {

    if (filePath.isEmpty()) {
      return QString();
    }
    outerRoot = CMakeProject::findProjectRoot(fileInfo.absolutePath());
  }
  if (outerRoot.isEmpty() || filePath.isEmpty()) {
    return outerRoot;
  }

  CMakeProject project;
  // A target declared in add_subdirectory() often needs the parent's
  // find_package(Qt6) and setup. Configure the workspace when it owns the
  // file, while still allowing an independent project under examples/.
  const auto workspaceTargets = project.parseExecutableTargets(outerRoot);
  if (!CMakeProject::targetForSource(workspaceTargets, outerRoot, filePath)
           .isEmpty())
    return outerRoot;
  QDir dir = fileInfo.absoluteDir();
  while (true) {
    const QString candidate = dir.absolutePath();
    if (candidate == outerRoot)
      break;
    if (CMakeProject::isCMakeProject(candidate)) {
      const QList<CMakeTargetInfo> executables =
          project.parseExecutableTargets(candidate);
      if (!executables.isEmpty() &&
          !CMakeProject::targetForSource(executables, candidate, filePath)
               .isEmpty()) {
        return candidate;
      }
    }
    if (!dir.cdUp()) {
      break;
    }
  }

  return outerRoot;
}

RunTarget RunTargetResolver::resolve(const RunTargetContext &context) {
  RunTarget target;
  target.filePath = context.filePath.trimmed();
  target.languageId = LanguageCatalog::normalize(context.languageId);

  const PythonBackendProject backend =
      PythonBackendProject::discover(context.projectRoot);
  if (backend.ownsFile(target.filePath) &&
      (target.filePath.isEmpty() || RunTemplateManager::instance()
                                        .getAssignmentForFile(target.filePath)
                                        .templateId.isEmpty())) {
    return backendTarget(backend, target.filePath);
  }

  if (target.filePath.isEmpty()) {
    target.unavailableReason = QCoreApplication::translate(
        "RunTarget", "Open and save a file to run it.");
    return target;
  }

  RunTemplateManager &templates = RunTemplateManager::instance();
  if (templates.getAllTemplates().isEmpty()) {
    templates.loadTemplates();
  }

  // Share the panel's project and engine selection for an unconfigured Run.
  // An explicit template (including a custom project recipe) still wins.
  if (target.languageId == "latex" &&
      templates.getAssignmentForFile(target.filePath).isEmpty()) {
    const QString main =
        LatexTools::mainFileFor(target.filePath, &target.unavailableReason);
    if (!target.unavailableReason.isEmpty())
      return target;
    const auto plan = LatexBuild::plan(main, {});
    if (!plan.error.isEmpty()) {
      target.unavailableReason = plan.error;
      return target;
    }
    const auto &command = plan.commands.first();
    target.kind = RunTarget::Kind::Template;
    target.filePath = main;
    target.templateName = command.program;
    target.program = command.program;
    target.arguments = command.arguments;
    target.workingDirectory = QFileInfo(main).absolutePath();
    return target;
  }

  target.templateId =
      templates.effectiveTemplateIdForFile(target.filePath, target.languageId);
  const RunTemplate runTemplate = templates.getTemplateById(target.templateId);
  target.templateName = runTemplate.name;

  const QPair<QString, QStringList> command =
      templates.buildCommand(target.filePath, target.languageId);
  target.program = command.first;
  target.arguments = command.second;
  target.workingDirectory =
      templates.getWorkingDirectory(target.filePath, target.languageId);
  target.environment =
      templates.getEnvironment(target.filePath, target.languageId);

  const QString filename = QFileInfo(target.filePath).fileName();
  const bool defaultPytest =
      target.languageId == "py" &&
      (filename.startsWith("test_") || filename.endsWith("_test.py")) &&
      templates.getAssignmentForFile(target.filePath).templateId.isEmpty();
  if (defaultPytest || target.templateId == "python_pytest_file" ||
      target.templateId == "python_pytest_workspace") {
    target.kind = RunTarget::Kind::Pytest;
    if (defaultPytest) {
      const auto python = PythonProjectEnvironment::resolve(
          backend.pythonPreference(), context.projectRoot, target.filePath);
      target.program = python.interpreter;
      target.templateId = "python_pytest_file";
      target.templateName = "pytest";
      target.arguments = {"-m", "pytest", "--tb=short", "-v", target.filePath};
      target.workingDirectory = context.projectRoot.isEmpty()
                                    ? QFileInfo(target.filePath).absolutePath()
                                    : context.projectRoot;
    }
    if (backend.isValid())
      target.environment["PYTHONPATH"] =
          backend.environment().value("PYTHONPATH");
    return target;
  }

  if (looksLikeStructuredTestRun(target.templateId, target.commandLine())) {
    target.kind = RunTarget::Kind::CTest;
    return target;
  }

  const bool cppLike = target.languageId == QLatin1String("cpp") ||
                       target.languageId == QLatin1String("c");
  const bool isCMakeLists = isCMakeListsFile(target.filePath);
  const bool isHeader = isHeaderFile(target.filePath);

  if ((cppLike || isCMakeLists) && isOverridableTemplate(target.templateId)) {
    const QString cmakeRoot =
        cmakeRootFor(target.filePath, context.projectRoot);
    if (!cmakeRoot.isEmpty()) {
      CMakeProject project;
      const QList<CMakeTargetInfo> executables =
          project.parseExecutableTargets(cmakeRoot);
      if (!executables.isEmpty()) {
        const CMakeTargetInfo *chosen = nullptr;

        const QString owner = CMakeProject::targetForSource(
            executables, cmakeRoot, target.filePath);
        if (!owner.isEmpty()) {
          chosen = findTarget(executables, owner);
        }

        if (!chosen) {
          chosen =
              findTarget(executables, context.preferredCMakeTarget.trimmed());
        }

        if (!chosen && executables.size() == 1 &&
            (isCMakeLists || CMakeProject::hasUnresolvedSources(executables))) {
          chosen = &executables.first();
        }

        if (chosen) {
          target.kind = RunTarget::Kind::CMakeExecutable;
          target.requiresBuild = true;
          target.cmakeRoot = cmakeRoot;
          target.cmakeBinaryDir = CMakeProject::resolveBinaryDirectory(
              cmakeRoot, context.cmakeBinaryDir);
          target.cmakeTargetName = chosen->name;
          target.ownedByCMakeTarget = !owner.isEmpty();
          target.program =
              CMakeProject::executablePathFor(*chosen, target.cmakeBinaryDir);
          applyAssignmentToExecutable(target);
          return target;
        }

        if (isCMakeLists || isHeader) {
          target.kind = RunTarget::Kind::CMakeExecutable;
          target.requiresBuild = true;
          target.needsTargetChoice = true;
          target.cmakeRoot = cmakeRoot;
          target.cmakeBinaryDir = CMakeProject::resolveBinaryDirectory(
              cmakeRoot, context.cmakeBinaryDir);
          target.program.clear();
          applyAssignmentToExecutable(target);
          return target;
        }
      }
    }
  }

  if (isHeader && target.program.isEmpty()) {
    target.kind = RunTarget::Kind::None;
    target.unavailableReason = QCoreApplication::translate(
        "RunTarget", "A header cannot be run on its own.");
    return target;
  }

  if (target.program.isEmpty()) {
    const QString suffix = QFileInfo(target.filePath).suffix();
    target.kind = RunTarget::Kind::None;
    target.unavailableReason =
        suffix.isEmpty()
            ? QCoreApplication::translate(
                  "RunTarget", "No run template is configured for this file.")
            : QCoreApplication::translate(
                  "RunTarget", "No run template is configured for .%1 files.")
                  .arg(suffix);
    return target;
  }

  target.kind = RunTarget::Kind::Template;
  return target;
}

RunTarget RunTargetResolver::backendTarget(const PythonBackendProject &project,
                                           const QString &filePath) {
  RunTarget target;
  if (!project.isValid()) {
    target.unavailableReason = project.error.isEmpty()
                                   ? QString("No Python web application found.")
                                   : project.error;
    return target;
  }
  const QString sourcePath = filePath.isEmpty() ? project.entryFile : filePath;
  target.filePath =
      project.entryFile.isEmpty() ? sourcePath : project.entryFile;
  target.languageId = "py";
  target.templateId = "python_backend";
  target.templateName = project.name();
  const auto assignment =
      RunTemplateManager::instance().getAssignmentForFile(sourcePath);
  PythonEnvironmentPreference preference = project.pythonPreference();
  if (!assignment.pythonMode.isEmpty() &&
      !project.settings.contains("pythonMode"))
    preference.mode = assignment.pythonMode;
  if (!assignment.pythonInterpreter.isEmpty() &&
      !project.settings.contains("pythonInterpreter"))
    preference.customInterpreter = assignment.pythonInterpreter;
  if (!assignment.pythonVenvPath.isEmpty() &&
      !project.settings.contains("pythonVenvPath"))
    preference.venvPath = assignment.pythonVenvPath;
  if (!assignment.pythonRequirementsFile.isEmpty() &&
      !project.settings.contains("pythonRequirementsFile"))
    preference.requirementsFile = assignment.pythonRequirementsFile;
  const auto python = PythonProjectEnvironment::resolve(
      preference, project.root, target.filePath, project.workingDirectory);
  if (!python.found) {
    target.unavailableReason = python.statusMessage;
    return target;
  }
  target.kind = RunTarget::Kind::PythonBackend;
  target.program = python.interpreter;
  target.arguments = QStringList{"-m", project.module()} +
                     project.serverArguments() + assignment.customArgs;
  target.workingDirectory = project.workingDirectory;
  target.environment = PythonProjectEnvironment::activationEnvironment(python);
  const auto environment = project.environment();
  for (auto it = environment.begin(); it != environment.end(); ++it)
    target.environment[it.key()] = it.value();
  for (auto it = assignment.customEnv.begin(); it != assignment.customEnv.end();
       ++it)
    target.environment[it.key()] =
        PythonProjectEnvironment::substituteVariables(
            it.value(), project.root, target.filePath, project.workingDirectory,
            preference);
  return target;
}
