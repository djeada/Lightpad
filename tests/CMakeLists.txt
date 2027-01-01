find_package(Qt6 REQUIRED COMPONENTS Test)
find_package(Python3 QUIET COMPONENTS Interpreter)

set(CMAKE_AUTOMOC ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")

# lightpad_test(<ctest name> <target> [<test property> <value>]...)
#
# Builds unit/<target>.cpp against the application code and registers it. Every
# test runs in its own XDG directories: without those, parallel tests share (and
# overwrite) the developer's real settings. Tests are headless, and DISPLAY is
# cleared because Qt WebEngine would otherwise open the desktop's GL driver in
# every test process. Chromium frees some objects with a mismatched size, which
# an ASan build would report as ours.
function(lightpad_test name target)
    add_executable(${target} unit/${target}.cpp)
    target_link_libraries(${target} PRIVATE lightpad_testlib Qt6::Test)
    add_test(NAME ${name} COMMAND ${target})
    set(home "${CMAKE_CURRENT_BINARY_DIR}/home/${target}")
    file(MAKE_DIRECTORY "${home}")
    set_tests_properties(${name} PROPERTIES
        TIMEOUT 120
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DISPLAY=;ASAN_OPTIONS=detect_leaks=0:new_delete_type_mismatch=0;XDG_CONFIG_HOME=${home}/config;XDG_DATA_HOME=${home}/data;XDG_CACHE_HOME=${home}/cache"
        ${ARGN})
    set_property(GLOBAL APPEND PROPERTY LIGHTPAD_TEST_TARGETS ${target})
endfunction()

# Core and editor
lightpad_test(CommandPaletteTests test_commandpalette)
lightpad_test(LoggerTests test_logger)
lightpad_test(ThemeTests test_theme)
lightpad_test(FileManagerTests test_filemanager)
lightpad_test(DocumentTests test_document)
lightpad_test(SettingsManagerTests test_settingsmanager)
lightpad_test(AsyncWorkerTests test_asyncworker)
lightpad_test(PluginManagerTests test_pluginmanager)
lightpad_test(VimModeTests test_vimmode)
lightpad_test(VimTerminalTests test_vimterminal)
lightpad_test(I18nTests test_i18n)
lightpad_test(AccessibilityTests test_accessibility)
lightpad_test(FileOpenGuardTests test_fileopenguard)
lightpad_test(RecoveryStoreTests test_recoverystore)
lightpad_test(DocumentRecoveryTests test_documentrecovery)
lightpad_test(GoToLineDialogTests test_gotolinedialog)
lightpad_test(GoToSymbolDialogTests test_gotosymboldialog)
lightpad_test(RecentFilesManagerTests test_recentfilesmanager)
lightpad_test(NavigationHistoryTests test_navigationhistory)
lightpad_test(MinimapTests test_minimap)
lightpad_test(SplitEditorContainerTests test_spliteditorcontainer)
lightpad_test(DockUtilsTests test_dockutils)
lightpad_test(FindReplacePanelTests test_findreplacepanel)
lightpad_test(SearchReplaceEngineTests test_searchreplaceengine)
lightpad_test(SearchReplaceWidgetTests test_searchreplacewidget)
lightpad_test(ImageViewerTests test_imageviewer)
lightpad_test(CsvViewerTests test_csvviewer)
lightpad_test(MarkdownToolsTests test_markdowntools)
lightpad_test(MarkdownPreviewPanelTests test_markdownpreviewpanel)
lightpad_test(LatexToolsTests test_latextools)
lightpad_test(LatexPreviewPanelTests test_latexpreviewpanel)
lightpad_test(LatexSyncTexTests test_latexsynctex)
lightpad_test(LatexWorkflowTests test_latexworkflows TIMEOUT 600)
if(HAVE_PDF_SUPPORT)
    lightpad_test(PdfViewerTests test_pdfviewer)
endif()
lightpad_test(DocumentSymbolsTests test_documentsymbols)
lightpad_test(IndentationTests test_indentation)
lightpad_test(TextTransformsTests test_texttransforms)
lightpad_test(CodeFoldingTests test_codefolding)
lightpad_test(MultiCursorTests test_multicursor)
lightpad_test(DocumentRegressionTests test_documentregression)
lightpad_test(SettingsRegressionTests test_settingsregression)
# These tests start a full window for each case. Instrumented builds can
# take several minutes when the other integration tests run in parallel.
lightpad_test(MainWindowTests test_mainwindow TIMEOUT 300)

# Language support
lightpad_test(LatexSyntaxPluginTests test_latexsyntaxplugin)
lightpad_test(LineTokenizerTests test_linetokenizer)
lightpad_test(DockerfileSyntaxPluginTests test_dockerfilesyntaxplugin)
lightpad_test(PluginBasedSyntaxHighlighterTests test_pluginbasedsyntaxhighlighter)
lightpad_test(CompletionInsertionTests test_completioninsertion)
lightpad_test(CompilerDiagnosticParserTests test_compilerdiagnosticparser)
lightpad_test(SyntaxPluginRegistryTests test_syntaxpluginregistry)
lightpad_test(CompletionProviderRegistryTests test_completionproviderregistry)
lightpad_test(CompletionEngineTests test_completionengine)
lightpad_test(LspClientTests test_lspclient)
lightpad_test(DiagnosticsManagerTests test_diagnosticsmanager)
lightpad_test(LanguageFeatureManagerTests test_languagefeaturemanager)
lightpad_test(EditorIntelligenceTests test_editorintelligence TIMEOUT 120)
lightpad_test(SymbolNavigationTests test_symbolnavigation)
lightpad_test(ProblemsPanelTests test_problemspanel)
lightpad_test(DiagnosticsRegressionTests test_diagnosticsregression)
lightpad_test(LspRegressionTests test_lspregression)

# Project tree
lightpad_test(FileDirTreeModelTests test_filedirtreemodel)
lightpad_test(FileDirTreeControllerTests test_filedirtreecontroller)
lightpad_test(ProjectSearchTests test_projectsearch)
lightpad_test(ExplorerSearchWidgetTests test_explorersearchwidget)

# Build, run, debug and test
lightpad_test(RunTargetResolverTests test_runtargetresolver)
lightpad_test(PythonBackendProjectTests test_pythonbackendproject)
lightpad_test(CMakeProjectTests test_cmakeproject)
lightpad_test(RunTemplateManagerTests test_runtemplatemanager)
lightpad_test(FormatTemplateManagerTests test_formattemplatemanager)
lightpad_test(TerminalTests test_terminal)
lightpad_test(TerminalTabWidgetTests test_terminaltabwidget)
lightpad_test(DapTests test_dap TIMEOUT 300)
lightpad_test(DebugGraphicsTests test_debuggraphics)
# Keep the rest of the suite headless. These tests run real Qt targets under
# GDB and need their own X server, including on machines with no display.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(XVFB_RUN xvfb-run)
    find_program(XAUTH xauth)
    if(XVFB_RUN AND XAUTH)
        set(gl_home "${CMAKE_CURRENT_BINARY_DIR}/home/opengl")
        file(MAKE_DIRECTORY "${gl_home}")
        add_test(NAME OpenGLDebuggingTests
            COMMAND "${XVFB_RUN}" -a "$<TARGET_FILE:test_dap>"
                testOpenGLCppObjectsAndMatrices testQtOpenGLDraw)
        set_tests_properties(OpenGLDebuggingTests PROPERTIES
            TIMEOUT 150
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LIBGL_ALWAYS_SOFTWARE=1;DEBUGINFOD_URLS=;ASAN_OPTIONS=detect_leaks=0:new_delete_type_mismatch=0;XDG_CONFIG_HOME=${gl_home}/config;XDG_DATA_HOME=${gl_home}/data;XDG_CACHE_HOME=${gl_home}/cache")
    endif()
endif()
lightpad_test(DapIntegrationTests test_dap_integration TIMEOUT 300 RUN_SERIAL TRUE)
lightpad_test(TestOutputParsersTests test_testoutputparsers)
lightpad_test(AutoTestRunnerTests test_autotestrunner)
lightpad_test(TestFileClassifierTests test_testfileclassifier)
lightpad_test(TestRunManagerTests test_testrunmanager)
lightpad_test(TestPanelTests test_testpanel)
lightpad_test(LaunchConfigurationsTests test_launchconfigurations)

# Database
lightpad_test(SqlStatementSplitterTests test_sqlstatementsplitter)
lightpad_test(DatabaseCoreTests test_databasecore)
lightpad_test(DatabaseToolsTests test_databasetools)
lightpad_test(DatabaseConnectionsTests test_databaseconnections)
lightpad_test(DatabaseLiveTests test_databaselive)
lightpad_test(DatabasePanelTests test_databasepanel)

# Git
lightpad_test(GitIntegrationTests test_gitintegration)
lightpad_test(GitRepoToolsTests test_gitrepotools)
lightpad_test(GitRepositoryStateTests test_gitrepositorystate)
lightpad_test(RepositoryStateMapWidgetTests test_repositorystatemapwidget)
lightpad_test(GitDiffModelTests test_gitdiffmodel)
lightpad_test(GitFileSystemModelTests test_gitfilesystemmodel)
lightpad_test(GitWorkbenchDialogTests test_gitworkbenchdialog)
lightpad_test(StagingCanvasDialogTests test_stagingcanvasdialog)
lightpad_test(GitObjectDatabaseTests test_gitobjectdatabase)
lightpad_test(GitObjectExplorerTests test_gitobjectexplorer)
lightpad_test(GitGraphWidgetTests test_gitgraphwidget)
lightpad_test(GitLogDialogTests test_gitlogdialog)
lightpad_test(GitComparisonTests test_gitcomparison)
lightpad_test(CompareAnythingDialogTests test_compareanythingdialog)
lightpad_test(GitSyncModelTests test_gitsyncmodel)
lightpad_test(BranchSyncRadarDialogTests test_branchsyncradardialog)
lightpad_test(CommitPlanTests test_commitplan)
lightpad_test(CommitCraftingDialogTests test_commitcraftingdialog)
lightpad_test(GitFileTimelineTests test_gitfiletimeline)
lightpad_test(GitOperationPreviewTests test_gitoperationpreview)
lightpad_test(GitIntegrationAdviceTests test_gitintegrationadvice)
lightpad_test(GitUndoPlanTests test_gitundoplan)
lightpad_test(GitTimeTravelTests test_gittimetravel)
lightpad_test(GitRebasePlanTests test_gitrebaseplan)
lightpad_test(GitConflictModelTests test_gitconflictmodel)
lightpad_test(GitConflictResolutionTests test_gitconflictresolution)
lightpad_test(GitMergePlanTests test_gitmergeplan)
lightpad_test(MergeStartDialogTests test_mergestartdialog)
lightpad_test(ConflictResolverViewTests test_conflictresolverview)
lightpad_test(ConflictCenterPanelTests test_conflictcenterpanel)
lightpad_test(GitRecoveryTests test_gitrecovery)
lightpad_test(GitStashShelfTests test_gitstashshelf)
lightpad_test(GitCommandLogTests test_gitcommandlog)
lightpad_test(GitBranchHygieneTests test_gitbranchhygiene)
lightpad_test(GitWorktreeMapTests test_gitworktreemap)
lightpad_test(GitBisectTests test_gitbisect)
lightpad_test(GitProvenanceTests test_gitprovenance)
lightpad_test(GitBlameWidgetTests test_gitblamewidget)
lightpad_test(GitSandboxTests test_gitsandbox)
lightpad_test(GitUiConsistencyTests test_gituiconsistency)

# AI assistant
lightpad_test(AiProviderTests test_aiprovider)
lightpad_test(AiEditTests test_aiedit)
lightpad_test(AiAgentTests test_aiagent)
lightpad_test(AiFeatureTests test_aifeatures)
lightpad_test(AiGhostTextTests test_aighosttext)
lightpad_test(AiMainWindowTests test_aimainwindow TIMEOUT 300)
# The sample extension is built as documented, so that a change to the
# extension interface cannot break it unnoticed.
add_subdirectory(../examples/ai-extension ai-extension)
add_dependencies(test_aifeatures sampleaiextension)
target_compile_definitions(test_aifeatures PRIVATE
    SAMPLE_AI_EXTENSION="$<TARGET_FILE:sampleaiextension>"
    SAMPLE_MCP_SERVER="${CMAKE_CURRENT_SOURCE_DIR}/../examples/ai-mcp-server/server.py")

# Helper processes the tests talk to
add_executable(fakedap_adapter unit/fakedapadapter_main.cpp)
target_link_libraries(fakedap_adapter PRIVATE Qt6::Core Qt6::Network)
add_dependencies(test_dap fakedap_adapter)
add_dependencies(test_debuggraphics fakedap_adapter)
add_dependencies(test_aifeatures fakedap_adapter)

add_executable(fakelsp_server unit/fakelspserver_main.cpp)
target_link_libraries(fakelsp_server PRIVATE Qt6::Core)
foreach(target test_languagefeaturemanager test_symbolnavigation test_lspregression
        test_editorintelligence)
    add_dependencies(${target} fakelsp_server)
    target_compile_definitions(${target} PRIVATE
        FAKE_LSP_SERVER_PATH="$<TARGET_FILE:fakelsp_server>")
endforeach()

target_compile_definitions(test_testpanel PRIVATE
    LIGHTPAD_TEST_UI_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/test_ui")

# Smoke tests
if(Python3_Interpreter_FOUND AND NOT WIN32)
    # Starts the real binary headless; see the script for what it guards.
    add_test(
        NAME AppLaunchSmoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/app_launch_smoke_test.py $<TARGET_FILE:Lightpad> 5
    )
    set_tests_properties(AppLaunchSmoke PROPERTIES
        SKIP_RETURN_CODE 2
        LABELS "integration"
        TIMEOUT 60
    )
    # What the release workflow runs on every package.
    add_test(
        NAME PackageSmoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/package_smoke_test.py $<TARGET_FILE:Lightpad>
    )
    set(home "${CMAKE_CURRENT_BINARY_DIR}/home/package_smoke")
    file(MAKE_DIRECTORY "${home}")
    set_tests_properties(PackageSmoke PROPERTIES
        SKIP_RETURN_CODE 2
        LABELS "integration"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DISPLAY=;HOME=${home};XDG_CONFIG_HOME=${home}/config;XDG_DATA_HOME=${home}/data;XDG_CACHE_HOME=${home}/cache"
        TIMEOUT 180
    )
    add_test(
        NAME DebugConfigurationRestartSmoke
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/scripts/debug_configuration_restart_smoke_test.py
            $<TARGET_FILE:Lightpad>
    )
    set_tests_properties(DebugConfigurationRestartSmoke PROPERTIES
        SKIP_RETURN_CODE 2
        LABELS "dap;integration"
        RUN_SERIAL TRUE
        TIMEOUT 180
    )
endif()

if(Python3_Interpreter_FOUND)
    add_test(
        NAME DapDebugpySmoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/debugpy_smoke_test.py
    )
    # Spawns a real debug adapter and asserts against wall-clock deadlines, so
    # it has to run on its own: sharing the machine with a parallel ctest run
    # makes it fail on timing rather than on behaviour.
    set_tests_properties(DapDebugpySmoke PROPERTIES
        SKIP_RETURN_CODE 2
        LABELS "dap;integration"
        RUN_SERIAL TRUE
        TIMEOUT 300
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )

    add_test(
        NAME DapGdbSmoke
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/gdb_dap_smoke_test.py
    )
    # Same again: this one also compiles a sample program with gcc before it
    # can start, which is the first thing to slow down under load.
    set_tests_properties(DapGdbSmoke PROPERTIES
        SKIP_RETURN_CODE 2
        LABELS "dap;integration"
        RUN_SERIAL TRUE
        TIMEOUT 300
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
endif()

get_property(test_targets GLOBAL PROPERTY LIGHTPAD_TEST_TARGETS)
add_custom_target(run_tests
    COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
    DEPENDS ${test_targets} fakedap_adapter fakelsp_server Lightpad
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)
