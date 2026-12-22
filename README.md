# Lightpad

Lightpad is a Qt 6-based code editor with a modern UI, built-in language tooling, and an extensible plugin system. It targets fast editing, project-level workflows, and developer-friendly features like LSP, Git, and debugging.

![Lightpad](https://github.com/user-attachments/assets/5beddbc9-4d6e-4345-85c9-358e0e15db41)

## Highlights
- Multi-language syntax highlighting with a plugin-based registry
- Autocompletion with keyword, snippet, and LSP providers
- LSP features: completion, hover, go-to definition, references, rename, quick fixes, parameter hints, inferred types, semantic colours and diagnostics
- Debug Adapter Protocol (DAP) client with breakpoints, sessions, watches, and debug console
- Git integration: status, diff gutter, staging, commits, branches, remotes, and stash
- Git object explorer: packfile browsing, hash search across packs and loose
  objects, object previews and dependency DAGs, and pack integrity checks
- Command palette, file quick open, go to symbol/line
- Resizable file explorer with background filename/content search, folder scopes,
  glob filters, multi-file operations and external drag-and-drop imports
- Search and replace across selections, open editors, or the project, with
  regex, selective previews, atomic file writes and batch undo
- Recovery drafts for unsaved and untitled documents, with preview and selective restoration
- Multi-cursor editing and split editors (horizontal/vertical)
- Problems panel, breadcrumbs, minimap, and integrated terminal
- Run and Debug from one launch target: the current file (resolved automatically, with per-file arguments, environment and build flags) or saved launch.json configurations and compounds, created from 39 templates for Python, Node.js/TypeScript, C/C++, Rust, Go, Java, .NET, Dart/Flutter, OCaml and tools, with debuggers that can be added as plain JSON ([Run and Debug](docs/RUN_AND_DEBUG.md))
- Format templates with per-project assignments
- Project-aware Cargo, Go package, and npm runs, with Rust/Go checks and Node.js language tooling
- FastAPI/Flask backend detection, shared Python environments, project database discovery, and pytest endpoint debugging
- Database workbench: SQLite, SQL Server, PostgreSQL and MySQL/MariaDB (also inside Docker containers) with connection templates for local and cloud databases, pasted connection URLs, project `.env`/compose detection, multiple connections, schema browser, result grids, exports, column insights and schema-aware SQL completion
- CSV and TSV table viewer with sorting, row filter, wrapped text and a row details pane
- Local AI assistant: chat, inline edits, code suggestions and an agent that asks before it writes or runs anything, using models on your own computer ([AI assistant](docs/AI_ASSISTANT.md))
- Image viewer and optional PDF viewer (Qt6Pdf)

## Supported languages (built-in syntax plugins)
Cpp, Python, JavaScript, TypeScript, Java, Rust, Go, HTML, CSS, JSON, YAML, Markdown, LaTeX, Shell, SQL, Make, CMake, Bazel, Meson, Ninja

## Install
Packages for Linux, macOS and Windows are on the
[releases page](https://github.com/djeada/Lightpad/releases). See
[docs/INSTALL.md](docs/INSTALL.md) for supported systems, checksums, updates and
removal.

## Build requirements
- C++17 compiler
- CMake 3.16+
- zlib development library (Debian/Ubuntu: `zlib1g-dev`)
- SQLite 3.37+ development library (Debian/Ubuntu: `libsqlite3-dev`)
- Qt 6 (Core, Widgets, Gui, Network, and Test when building tests)
- Optional: Qt6Pdf + Qt6PdfWidgets for the PDF viewer
  - Disable with `-DENABLE_PDF_SUPPORT=OFF`
- Qt6WebEngineWidgets enables the browser-based Markdown preview when available.

## Build on Linux (Ubuntu/Debian)
```bash
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
./scripts/install-deps.sh
cmake -S . -B build -DBUILD_TESTS=ON
cmake --build build
```

Run it:
```bash
./build/App/Lightpad
```

Run tests (optional):
```bash
ctest --test-dir build --output-on-failure
```

## Build with Makefile shortcuts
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

## Build on macOS
```bash
brew install qt cmake zlib sqlite
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
cmake -S . -B build -DBUILD_TESTS=ON -DCMAKE_PREFIX_PATH="$(brew --prefix sqlite)"
cmake --build build
./build/App/Lightpad.app/Contents/MacOS/Lightpad
```

## Build on Windows
1. Install Qt 6, CMake, and vcpkg.
2. Install zlib and SQLite with `vcpkg install zlib:x64-windows-static-md sqlite3:x64-windows-static-md`.
3. Configure CMake with your Qt prefix, `-DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake`, and `-DVCPKG_TARGET_TRIPLET=x64-windows-static-md`, then build.
4. The binary is produced in the build output directory.

## Diagnostics
For plugin and startup diagnostics, run:
```bash
LIGHTPAD_LOG_LEVEL=debug ./build/App/Lightpad
```

## Project configuration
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

## Documentation
- User manual: docs/USER_MANUAL.md
- Installing, updating and removing: [docs/INSTALL.md](docs/INSTALL.md)
- AI assistant, privacy and permissions: [docs/AI_ASSISTANT.md](docs/AI_ASSISTANT.md)
- AI providers, tools and MCP servers: [docs/AI_EXTENSIONS.md](docs/AI_EXTENSIONS.md)
- Release check of the AI features: [docs/AI_RELEASE_CHECKLIST.md](docs/AI_RELEASE_CHECKLIST.md)
- Keyboard shortcuts: docs/KEYBOARD_SHORTCUTS.md
- File explorer and project search: docs/FILE_EXPLORER.md
- Search and replace across editors and project files: [docs/SEARCH_REPLACE.md](docs/SEARCH_REPLACE.md)
- Unsaved documents and recovery: [docs/DOCUMENT_RECOVERY.md](docs/DOCUMENT_RECOVERY.md)
- Git objects, packfiles and DAGs: [docs/GIT_OBJECT_EXPLORER.md](docs/GIT_OBJECT_EXPLORER.md)
- Go to Definition: docs/GO_TO_DEFINITION.md
- Plugin development: docs/PLUGIN_DEVELOPMENT.md
- Syntax plugins: docs/SYNTAX_PLUGINS.md
- Rust, Go, and Node.js workflows: [docs/RUST_GO_NODEJS.md](docs/RUST_GO_NODEJS.md)
- Database tools: docs/DATABASE_TOOLS.md
- Python backend workflows and gap audit: [docs/PYTHON_BACKENDS.md](docs/PYTHON_BACKENDS.md)

## Contributing
See CONTRIBUTING.md for the workflow and guidelines.

## License
GPL-3.0. See LICENSE for details.

## Third-Party Licenses
This application uses the Qt framework, which is available under LGPLv3.
Qt is a registered trademark of The Qt Company Ltd. and its subsidiaries.
Licensing details: https://www.qt.io/licensing/
Qt source code: https://www.qt.io/download-open-source
