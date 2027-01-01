# Plugin Development Guide

This guide explains how to create plugins for Lightpad.

## Overview

Lightpad's plugin system allows you to extend the editor with:
- New syntax highlighting rules
- Custom themes
- Additional tools and features

Plugins are Qt plugins that implement specific interfaces.

Model servers and tools for the AI assistant use a separate interface; see
[AI_EXTENSIONS.md](AI_EXTENSIONS.md).

## Bringing a Vim or Neovim plugin

You can keep your existing plugin and its tests. The installed editor runs
Vimscript or Lua in a [Lightpad session](USER_MANUAL.md#vim-and-neovim-plugins).
Use the Qt interfaces below if you need to change Lightpad's own editor UI.

### Try a plugin straight from a checkout

1. Open **View → Vim and Neovim Setup…**. Select the editor you develop for.
2. Click **Add Folder…** and choose your checkout, or try the included
   [examples/vim-plugin](../examples/vim-plugin). Select the directory **above**
   `plugin/`. Lightpad keeps a path so your edits apply on the next launch.
3. Choose **Try Once** and run `:verbose command LightpadBuild` for the
   sample. The output should point to
   [lightpad_build.vim](../examples/vim-plugin/plugin/lightpad_build.vim).
   Check a real plugin with `:scriptnames` and `:messages`.
4. Exit with `:qa`, click **Save**, and open a project file in that editor.
   For a trusted project with a Makefile, run `:LightpadBuild`. The example
   uses the current compiler settings and opens quickfix for diagnostics.
   Set `:setlocal makeprg=cmake\ --build\ build` first for a configured
   CMake build directory. Use `:cnext` and `:cprev` to navigate errors.

The example leaves your shortcuts alone. To bind it in a Vimscript startup
file, use the following mapping.

```vim
nmap <F5> <Plug>(LightpadBuild)
```

For Neovim's `init.lua`, use the command directly.

```lua
vim.keymap.set('n', '<F5>', '<cmd>LightpadBuild<CR>', { desc = 'Build project' })
```

### Keep one setup across environments

- Leave Configuration empty for your usual plugin manager. If the manager
  rebuilds `runtimepath` at startup, declare a local development checkout
  through its own configuration instead of adding it twice.
- Select a **Folder** to use an entire configuration, including sibling
  `lua/`, `autoload/` and `pack/` trees. Select a **File** to pass just the
  chosen startup script to `-u`. Only choose trusted code. Try Once runs it
  with your normal user permissions.
- Lightpad adds the config folder and extra folders in order to
  `runtimepath` and `packpath` before startup. Existing paths are retained.
  It adds `after/` directories at the end in reverse order. For an optional
  package under `pack/vendor/opt/demo/`, use `:packadd demo`. Check the final
  paths with `:set runtimepath?` and `:set packpath?`.
- Use `$LIGHTPAD_EDITOR` in Vimscript or `vim.env.LIGHTPAD_EDITOR` in Lua
  if your plugin needs a session-specific setting. It contains `vim` or
  `nvim`. Use `has('nvim')` to decide whether Neovim APIs are available.
  A Lua-only plugin needs Neovim. Install external providers, parsers and
  executables as you would for a standalone editor.
- If a mapping is missing, try `:verbose nmap <F5>`. If startup fails, use
  **Start clean** to check the executable, then re-enable your setup and
  test one plugin folder at a time. This switch skips custom startup files
  and plugin folders.

### Share shortcuts with built-in Vim mode

Click **edit Lightpad’s vimrc** in Setup. Copy portable mappings and options
into that file, or use `:source` for a file containing shared Vimscript
bindings. For example, a Neovim `vim.keymap.set('i', 'jk', '<Esc>')` becomes
`inoremap jk <Esc>`. Bind a command that needs the full plugin host to an
editor session, or use Lightpad's own preview commands.

```vim
inoremap jk <Esc>
nnoremap <leader>n :Nvim<CR>
nnoremap <leader>v :Vim<CR>
nnoremap <leader>p :MarkdownPreview<CR>
nnoremap <leader>b :LatexBuild<CR>
```

Save the file and run `:source $MYVIMRC` in built-in mode to reload it.
The built-in interpreter supports a [subset of Vim commands](KEYBOARD_SHORTCUTS.md).
Lua callbacks, plugin managers and `<Plug>` mappings run inside the installed
editor. A native Lightpad plugin uses the API below.

## Plugin Types

### Base Plugin (IPlugin)

All plugins must implement the `IPlugin` interface:

```cpp
#include "plugins/iplugin.h"

class MyPlugin : public QObject, public IPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IPlugin_iid FILE "myplugin.json")
    Q_INTERFACES(IPlugin)
    
public:
    PluginMetadata metadata() const override {
        return {
            "com.example.myplugin",  // Unique ID
            "My Plugin",              // Display name
            "1.0.0",                  // Version
            "Author Name",            // Author
            "Plugin description",     // Description
            "tool",                   // Category
            {}                        // Dependencies
        };
    }
    
    bool initialize() override {
        // Setup plugin
        return true;
    }
    
    void shutdown() override {
        // Cleanup
    }
    
    bool isLoaded() const override {
        return m_loaded;
    }
    
private:
    bool m_loaded = false;
};
```

### Syntax Plugin (ISyntaxPlugin)

For adding syntax highlighting:

```cpp
#include "plugins/isyntaxplugin.h"

class RustSyntaxPlugin : public QObject, public ISyntaxPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID ISyntaxPlugin_iid FILE "rustsyntax.json")
    Q_INTERFACES(ISyntaxPlugin)
    
public:
    PluginMetadata metadata() const override {
        return {
            "com.lightpad.syntax.rust",
            "Rust Syntax",
            "1.0.0",
            "Lightpad Team",
            "Rust language syntax highlighting",
            "syntax",
            {}
        };
    }
    
    QString languageId() const override {
        return "rust";
    }
    
    QString languageName() const override {
        return "Rust";
    }
    
    QStringList fileExtensions() const override {
        return {"rs"};
    }
    
    QVector<SyntaxRule> syntaxRules() const override {
        QVector<SyntaxRule> rules;
        
        // Keywords
        QTextCharFormat keywordFormat;
        keywordFormat.setForeground(Qt::blue);
        keywordFormat.setFontWeight(QFont::Bold);
        
        QStringList keywords = {
            "fn", "let", "mut", "const", "if", "else",
            "match", "loop", "while", "for", "return",
            "struct", "enum", "impl", "trait", "pub",
            "use", "mod", "crate", "self", "super"
        };
        
        for (const QString& keyword : keywords) {
            SyntaxRule rule;
            rule.pattern = QRegularExpression("\\b" + keyword + "\\b");
            rule.format = keywordFormat;
            rules.append(rule);
        }
        
        // Strings
        QTextCharFormat stringFormat;
        stringFormat.setForeground(Qt::darkGreen);
        rules.append({QRegularExpression("\".*\""), stringFormat, "string"});
        
        // Comments
        QTextCharFormat commentFormat;
        commentFormat.setForeground(Qt::gray);
        rules.append({QRegularExpression("//[^\n]*"), commentFormat, "comment"});
        
        return rules;
    }
    
    QVector<MultiLineBlock> multiLineBlocks() const override {
        QTextCharFormat commentFormat;
        commentFormat.setForeground(Qt::gray);
        
        return {{
            QRegularExpression("/\\*"),
            QRegularExpression("\\*/"),
            commentFormat
        }};
    }
    
    QStringList keywords() const override {
        return {
            "fn", "let", "mut", "const", "if", "else",
            "match", "loop", "while", "for", "return"
        };
    }
    
    QPair<QString, QPair<QString, QString>> commentStyle() const override {
        return {"//", {"/*", "*/"}};
    }
    
    // IPlugin interface
    bool initialize() override { m_loaded = true; return true; }
    void shutdown() override { m_loaded = false; }
    bool isLoaded() const override { return m_loaded; }
    
private:
    bool m_loaded = false;
};
```

## Plugin Metadata File

Create a JSON metadata file (e.g., `myplugin.json`):

```json
{
    "id": "com.example.myplugin",
    "name": "My Plugin",
    "version": "1.0.0",
    "author": "Your Name",
    "description": "A sample plugin",
    "category": "tool",
    "dependencies": []
}
```

## Building Plugins

### CMakeLists.txt

```cmake
cmake_minimum_required(VERSION 3.16)
project(MyPlugin)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

# Include Lightpad headers
include_directories(${LIGHTPAD_INCLUDE_DIR}/plugins)

add_library(myplugin SHARED
    myplugin.cpp
    myplugin.json
)

target_link_libraries(myplugin Qt6::Core Qt6::Widgets)

# Install to plugin directory
install(TARGETS myplugin DESTINATION ${LIGHTPAD_PLUGIN_DIR})
```

### Build Commands

```bash
mkdir build && cd build
cmake -DLIGHTPAD_INCLUDE_DIR=/path/to/lightpad/App ..
cmake --build .
```

## Plugin Installation

Copy the compiled plugin to:

| Platform | Location |
|----------|----------|
| Linux    | `~/.local/share/lightpad/plugins/` |
| Windows  | `%APPDATA%/Local/Lightpad/plugins/` |
| macOS    | `~/Library/Application Support/Lightpad/plugins/` |

## Plugin Lifecycle

1. **Discovery:** PluginManager scans plugin directories
2. **Loading:** Plugin's shared library is loaded
3. **Initialization:** `initialize()` is called
4. **Running:** Plugin provides functionality
5. **Shutdown:** `shutdown()` is called before unloading
6. **Unloading:** Shared library is unloaded

## Best Practices

### Error Handling

```cpp
bool initialize() override {
    try {
        // Initialization code
        m_loaded = true;
        return true;
    } catch (const std::exception& e) {
        qWarning() << "Plugin init failed:" << e.what();
        return false;
    }
}
```

### Resource Cleanup

```cpp
void shutdown() override {
    // Release resources
    m_resources.clear();
    m_loaded = false;
}
```

### Settings Storage

```cpp
QJsonObject settings() const override {
    return m_settings;
}

void setSettings(const QJsonObject& settings) override {
    m_settings = settings;
    applySettings();
}
```

### Logging

```cpp
#include "core/logging/logger.h"

void doSomething() {
    LOG_INFO("Plugin: doing something");
    LOG_DEBUG("Plugin: detailed info");
    LOG_WARNING("Plugin: potential issue");
    LOG_ERROR("Plugin: error occurred");
}
```

## Debugging Plugins

### Enable Debug Logging

Set environment variable:
```bash
LIGHTPAD_LOG_LEVEL=debug ./Lightpad
```

### Check Plugin Loading

Check log output for:
```
[INFO] Loaded plugin: My Plugin v1.0.0
```

Or errors:
```
[ERROR] Failed to load plugin /path/to/plugin.so: <error message>
```

## Example Plugins

See the `examples/plugins/` directory for complete examples:
- `rust_syntax/` - Rust syntax highlighting
- `custom_theme/` - Custom color theme
- `word_count/` - Word count tool

## API Reference

### IPlugin Interface

| Method | Description |
|--------|-------------|
| `metadata()` | Returns plugin metadata |
| `initialize()` | Called when plugin is loaded |
| `shutdown()` | Called before plugin is unloaded |
| `isLoaded()` | Returns true if plugin is active |
| `settings()` | Returns plugin settings |
| `setSettings()` | Updates plugin settings |

### ISyntaxPlugin Interface

| Method | Description |
|--------|-------------|
| `languageId()` | Returns language identifier |
| `languageName()` | Returns display name |
| `fileExtensions()` | Returns supported extensions |
| `syntaxRules()` | Returns highlighting rules |
| `multiLineBlocks()` | Returns multi-line patterns |
| `keywords()` | Returns language keywords |
| `commentStyle()` | Returns comment syntax |

## Getting Help

- **GitHub Issues:** Report bugs or request features
- **Documentation:** Check the docs/ directory
- **Examples:** Study example plugins
