cmake_minimum_required(VERSION 3.16 FATAL_ERROR)

project(Lightpad VERSION 0.1 LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND
   NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Shown by "Lightpad --version". Releases pass the tag.
set(LIGHTPAD_VERSION "${PROJECT_VERSION}-dev" CACHE STRING "Version to show")

# Option to build tests
option(BUILD_TESTS "Build the test suite" ON)

option(ENABLE_PDF_SUPPORT "Enable PDF viewer support (requires Qt6Pdf)" ON)

option(ENABLE_WEBENGINE "Use Qt WebEngine for Markdown preview when available" ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Gui Network)
if(ENABLE_WEBENGINE)
    find_package(Qt6 QUIET COMPONENTS WebEngineWidgets)
endif()
if(ENABLE_PDF_SUPPORT)
    find_package(Qt6 QUIET COMPONENTS Pdf PdfWidgets)
endif()

if(ENABLE_PDF_SUPPORT AND Qt6Pdf_FOUND AND Qt6PdfWidgets_FOUND)
    set(HAVE_PDF_SUPPORT TRUE)
    message(STATUS "PDF support: enabled")
else()
    set(HAVE_PDF_SUPPORT FALSE)
    if(ENABLE_PDF_SUPPORT)
        message(STATUS "PDF support: disabled (Qt6Pdf/Qt6PdfWidgets not found)")
    else()
        message(STATUS "PDF support: disabled (by option)")
    endif()
endif()

if(ENABLE_WEBENGINE AND Qt6WebEngineWidgets_FOUND)
    set(HAVE_WEBENGINE TRUE)
    message(STATUS "WebEngine support: enabled")
else()
    set(HAVE_WEBENGINE FALSE)
    if(ENABLE_WEBENGINE)
        message(STATUS "WebEngine support: disabled (Qt6WebEngineWidgets not found)")
    else()
        message(STATUS "WebEngine support: disabled (by option)")
    endif()
endif()

find_package(ZLIB REQUIRED)
find_package(SQLite3 3.37 REQUIRED)

# forkpty is opaque to GCC's coverage runtime. Do not let execvp flush the
# parent's inherited counters in the child after descriptor cleanup.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-fno-builtin-execvp)
endif()

# Add the App subdirectory
add_subdirectory(App)

# Add tests subdirectory if enabled
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
