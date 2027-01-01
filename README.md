<div align="center">

# Lightpad

**A fast, native IDE for C++, Rust, Python and more, with an AI assistant that runs on your own computer.**

[![Build and test](https://github.com/djeada/Lightpad/actions/workflows/build-and-test.yml/badge.svg?branch=master)](https://github.com/djeada/Lightpad/actions/workflows/build-and-test.yml)
[![Release](https://img.shields.io/github/v/release/djeada/Lightpad)](https://github.com/djeada/Lightpad/releases)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52)

[Install](#install) · [Build](#build-from-source) · [AI assistant](docs/AI_ASSISTANT.md) · [User manual](docs/USER_MANUAL.md) · [Shortcuts](docs/KEYBOARD_SHORTCUTS.md)

![Lightpad completes C++ with clangd, takes a suggestion from a local model, runs the program, stops at a conditional breakpoint, and applies a reviewed AI edit](docs/images/demo.gif)

<sub>Recorded in Lightpad with clangd, GDB and <code>qwen2.5-coder:7b</code> on Ollama. Waiting times are shortened.</sub>

</div>

## Why Lightpad

- **Native, not a browser.** C++ and Qt 6 Widgets. Only the lines you see are highlighted, so long files stay quick to open and scroll.
- **Private AI.** Models run on your own computer and AI requests are offline-only by default. No account and no usage data.
- **Choose when the agent asks.** By default the agent edits files and runs commands automatically. Choose **Asks first** to review each step before it happens.
- **One button to run or debug.** Lightpad finds the build, the program and the debugger for the current file.

## A closer look

<table>
<tr>
<td width="50%" valign="top">

**Debugger**<br>
Conditional breakpoints, values next to the code, call stack, watches and a console.

<a href="docs/images/debugger.png"><img src="docs/images/debugger.png" alt="Lightpad stopped at a conditional breakpoint, showing the local variables"></a>

</td>
<td width="50%" valign="top">

**AI agent**<br>
Finds the code, changes it and runs the tests. Review every step first, or let it work.

<a href="docs/images/ai-agent.png"><img src="docs/images/ai-agent.png" alt="The agent proposing an edit as a diff with Refuse and Apply buttons"></a>

</td>
</tr>
<tr>
<td width="50%" valign="top">

**Database workbench**<br>
SQLite, PostgreSQL, MySQL/MariaDB and SQL Server, with a schema browser and result grids.

<a href="docs/images/database.png"><img src="docs/images/database.png" alt="An SQL query and its results in the database workbench"></a>

</td>
<td width="50%" valign="top">

**Themes**<br>
11 built-in themes, with precise colours for C++, Rust and LaTeX. Or make your own.

<a href="docs/images/themes.png"><img src="docs/images/themes.png" alt="The same C++ code in six built-in themes"></a>

</td>
</tr>
</table>

## Features

### Edit
- Completion, hover, go to definition, references, rename, quick fixes, parameter hints, inferred types and diagnostics from [language servers](docs/LANGUAGE_SERVERS.md)
- Multiple cursors, split editors, minimap, breadcrumbs, Vim mode and a command palette
- [Open in Vim or Neovim](docs/USER_MANUAL.md#vim-and-neovim-plugins) with your own plugins, mappings and project builds
- [Search and replace](docs/SEARCH_REPLACE.md) across selections, open editors or the project, with regex, previews and batch undo
- [Recovery drafts](docs/DOCUMENT_RECOVERY.md) for unsaved and untitled documents
- Viewers for images and optional PDFs, plus [CSV and TSV tables](docs/USER_MANUAL.md#csv-and-tsv-files) with column filters, numeric sorting and export

### Run, debug and test
- [Run and debug](docs/RUN_AND_DEBUG.md) the current file, or saved `launch.json` configurations and compounds
- 39 templates for Python, Node.js/TypeScript, C/C++, Rust, Go, Java, .NET, Dart/Flutter, OCaml and tools
- Any debugger that speaks the Debug Adapter Protocol, added as plain JSON
- [Inspect an OpenGL draw](docs/USER_MANUAL.md#inspecting-an-opengl-draw) at a C++ breakpoint, trace a vertex through its matrix and compare two frames in the [Qt paper boat example](examples/qt-opengl)
- [Cargo, Go and npm projects](docs/RUST_GO_NODEJS.md), a [test explorer](docs/TEST_EXPLORER.md), and [FastAPI and Flask backends](docs/PYTHON_BACKENDS.md)
- [Build LaTeX projects](docs/USER_MANUAL.md#latex) with latexmk, resolve citations and references, and jump between the source and PDF with SyncTeX
- [Integrated terminal](docs/USER_MANUAL.md#integrated-terminal) with shell profiles, split panes and scrollback search, plus a Problems panel

### AI on your computer
- Chat with file references, inline edits, suggestions while typing, and an agent
- Works with Ollama, LM Studio, the llama.cpp server and other OpenAI-compatible servers
- Explains failed tests and paused programs, and drafts SQL from your schema
- [Privacy rules and permissions](docs/AI_ASSISTANT.md) you can read and change, and [plugins and MCP servers](docs/AI_EXTENSIONS.md)

### Git and data
- Status, diff gutter, staging, commits, branches, remotes and stash
- [Git object explorer](docs/GIT_OBJECT_EXPLORER.md): packfiles, hash search, dependency graphs and integrity checks
- [Database tools](docs/DATABASE_TOOLS.md), also for databases inside Docker containers, with exports, column insights and schema-aware completion

### Languages
Built-in highlighting for C++, Python, JavaScript, TypeScript, Java, Rust, Go, HTML, CSS, JSON, YAML, Markdown, LaTeX, Shell, SQL, Make, CMake, Bazel, Meson and Ninja. [Syntax plugins](docs/SYNTAX_PLUGINS.md) add more.

## Install

Packages for Linux, macOS and Windows are on the
[releases page](https://github.com/djeada/Lightpad/releases). See
[docs/INSTALL.md](docs/INSTALL.md) for supported systems, checksums, updates and
removal.

> [!NOTE]
> Release 0.1.3 is older than the AI assistant and other features shown here.
> Until the next release, build from source to get them.

### Turn on the AI assistant

```bash
ollama pull qwen2.5-coder:7b
```

Then choose **AI → Set Up Local AI… → Look for Local Servers** in Lightpad.

## Build from source

On Ubuntu or Debian:

```bash
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
./scripts/install-deps.sh
cmake -S . -B build -DBUILD_TESTS=ON
cmake --build build
./build/App/Lightpad
```

Run the tests with `ctest --test-dir build --output-on-failure`.

### Small build

Run `make compact` to build just the application in `build-compact`. It keeps
Markdown preview in Qt's text browser and omits the PDF viewer, Qt WebEngine
and test binaries. Your normal build directory is unchanged.

With CMake directly, run

```bash
cmake -S . -B build-compact -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DBUILD_TESTS=OFF -DENABLE_PDF_SUPPORT=OFF -DENABLE_WEBENGINE=OFF
cmake --build build-compact --config MinSizeRel --target Lightpad --parallel
```

The compact profile uses `-Oz` and link-time optimization where supported.
On Linux with GCC or Clang, the executable is stripped. To check its size and run the
editor and assistant smoke test with system Qt libraries, use

```bash
wc -c build-compact/App/Lightpad
QT_QPA_PLATFORM=offscreen python3 scripts/package_smoke_test.py build-compact/App/Lightpad
```

<details>
<summary><b>Requirements</b></summary>

- C++17 compiler
- CMake 3.16+
- zlib development library (Debian/Ubuntu: `zlib1g-dev`)
- SQLite 3.37+ development library (Debian/Ubuntu: `libsqlite3-dev`)
- Qt 6 (Core, Widgets, Gui, Network, and Test when building tests)
- Optional: Qt6Pdf + Qt6PdfWidgets for the PDF viewer
  - Disable with `-DENABLE_PDF_SUPPORT=OFF`
- Qt6WebEngineWidgets enables the browser-based Markdown preview when available.
  - Use the built-in text browser instead with `-DENABLE_WEBENGINE=OFF`.

</details>

<details>
<summary><b>macOS</b></summary>

```bash
brew install qt cmake zlib sqlite
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
cmake -S . -B build -DBUILD_TESTS=ON -DCMAKE_PREFIX_PATH="$(brew --prefix sqlite)"
cmake --build build
./build/App/Lightpad.app/Contents/MacOS/Lightpad
```

</details>

<details>
<summary><b>Windows</b></summary>

1. Install Qt 6, CMake, and vcpkg.
2. Install zlib and SQLite with `vcpkg install zlib:x64-windows-static-md sqlite3:x64-windows-static-md`.
3. Configure CMake with your Qt prefix, `-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake`, and `-DVCPKG_TARGET_TRIPLET=x64-windows-static-md`, then build.
4. The binary is produced in the build output directory.

</details>

<details>
<summary><b>Makefile shortcuts</b></summary>

```bash
make install
make build
make run
```

`make install` calls `scripts/install-deps.sh`, which installs the default Qt6-based development toolchain on supported platforms.
Use `make install INSTALL_ARGS=--dry-run` to preview what it will do.

Run `make test` to build and run the test suite. Use `make format-check` to
check C and C++ formatting in the application and unit tests without changing
files. `make format` applies the same checks with clang-format and leaves
bundled libraries and project templates alone.

</details>

<details>
<summary><b>Settings, project files and logs</b></summary>

Lightpad stores project-specific settings in a `.lightpad/` directory at the project root:
- `run_config.json` for per-file run settings (template, arguments, environment, ...)
- `format_config.json` for formatter assignments
- `highlight_config.json` for language overrides
- `backend.json` for optional Python web application settings and project tasks
- `debug/launch.json` for saved run and debug configurations (VS Code format), plus `debug/breakpoints.json` and `debug/watches.json`

User settings are stored in:
- Linux: `~/.config/Lightpad/Lightpad/settings.json`
- Windows: `%LOCALAPPDATA%/Lightpad/Lightpad/settings.json`
- macOS: `~/Library/Preferences/Lightpad/Lightpad/settings.json`

Plugins are discovered from:
- App dir: `<app>/plugins`
- User: `AppDataLocation/plugins`
- Linux system: `/usr/lib/lightpad/plugins`, `/usr/local/lib/lightpad/plugins`

For plugin and startup diagnostics, run:
```bash
LIGHTPAD_LOG_LEVEL=debug ./build/App/Lightpad
```

</details>

## Documentation

| | |
|---|---|
| **Start** | [User manual](docs/USER_MANUAL.md) · [Install](docs/INSTALL.md) · [Keyboard shortcuts](docs/KEYBOARD_SHORTCUTS.md) |
| **Edit** | [Language servers](docs/LANGUAGE_SERVERS.md) · [Go to definition](docs/GO_TO_DEFINITION.md) · [Search and replace](docs/SEARCH_REPLACE.md) · [File explorer](docs/FILE_EXPLORER.md) · [Recovery](docs/DOCUMENT_RECOVERY.md) |
| **Run** | [Run and debug](docs/RUN_AND_DEBUG.md) · [Test explorer](docs/TEST_EXPLORER.md) · [Rust, Go and Node.js](docs/RUST_GO_NODEJS.md) · [Python backends](docs/PYTHON_BACKENDS.md) |
| **AI** | [Assistant, privacy and permissions](docs/AI_ASSISTANT.md) · [Providers, tools and MCP](docs/AI_EXTENSIONS.md) · [Release check](docs/AI_RELEASE_CHECKLIST.md) |
| **Data** | [Databases](docs/DATABASE_TOOLS.md) · [Git objects](docs/GIT_OBJECT_EXPLORER.md) |
| **Extend** | [Plugin development](docs/PLUGIN_DEVELOPMENT.md) · [Syntax plugins](docs/SYNTAX_PLUGINS.md) |

## Contributing
See [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow and guidelines.

## License
GPL-3.0. See [LICENSE](LICENSE) for details.

## Third-Party Licenses
This application uses the Qt framework, which is available under LGPLv3.
Qt is a registered trademark of The Qt Company Ltd. and its subsidiaries.
Licensing details: https://www.qt.io/licensing/
Qt source code: https://www.qt.io/download-open-source
