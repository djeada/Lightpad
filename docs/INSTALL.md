# Installing Lightpad

## Supported systems

| System | Package | Needs |
|--------|---------|-------|
| Linux x86-64 | `Lightpad-<version>-Linux-x86_64.AppImage` | glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36), X11 or XWayland, OpenGL |
| macOS, Apple silicon | `Lightpad-<version>-macOS-arm64.zip` | macOS 12 or newer |
| Windows x64 | `Lightpad-<version>-Windows-x64.zip` | Windows 10 (1809) or newer |

Releases up to 0.1.3 have names without a version, and no checksum file. For
other systems, such as Macs with an Intel processor, build from source as
described in the [README](../README.md).

The release workflow starts each package on Ubuntu 22.04 and 24.04 and on
GitHub's current macOS and Windows machines. It checks opening, editing, undo
and saving, and the AI workflow with a scripted model server. The minimum
versions in the table come from the libraries used and are not tested
separately.

Qt is part of the packages. Compilers, debuggers, Git, language servers and
model servers are not; Lightpad uses the ones on your computer.

## Check the download

Get `SHA256SUMS` from the same release and compare:

```bash
sha256sum --check --ignore-missing SHA256SUMS       # Linux
shasum -a 256 --check --ignore-missing SHA256SUMS   # macOS
```

```powershell
Get-FileHash .\Lightpad-*-Windows-x64.zip           # Windows, compare by eye
```

This finds damaged downloads. The packages are not signed by a registered
developer, so it does not prove who made them.

## Install

**Linux**

```bash
chmod +x Lightpad-*-Linux-x86_64.AppImage
mkdir -p ~/.local/bin
mv Lightpad-*-Linux-x86_64.AppImage ~/.local/bin/lightpad
lightpad
```

AppImages need FUSE 2 (`libfuse2` on Ubuntu 22.04, `libfuse2t64` on 24.04).
Without it, start with `APPIMAGE_EXTRACT_AND_RUN=1 lightpad`. If OpenGL
libraries are missing, install `libopengl0`, `libglx0` and `libegl1`.

**macOS**: unpack the archive and move `Lightpad.app` to *Applications*. macOS
blocks the first start because the app is not notarized. After you checked the
download, allow it in *System Settings → Privacy & Security → Open Anyway*.

**Windows**: unpack the archive into a folder of its own, such as
`%LOCALAPPDATA%\Programs\Lightpad`, and start `Lightpad.exe`. SmartScreen may
warn about an unknown publisher.

**From source, on Linux**: after building, `cmake --install build --prefix
~/.local` installs the program, a menu entry and an icon. The files are listed
in `build/install_manifest.txt`.

`Lightpad --version` prints the version.

## Set up a local model

This is optional; the editor works without it. Choose *Set Up AI* in the status
bar or **AI → Set Up Local AI…**. No account is needed. See
[AI_ASSISTANT.md](AI_ASSISTANT.md).

## Update

Lightpad does not look for updates and makes no request about them. To hear
about new versions, watch the releases on GitHub.

1. Close Lightpad.
2. Keep the old package, and copy your settings folder (below).
3. Check the new download and put it in place of the old one.

## Go back to an earlier version

1. Close Lightpad.
2. Put the old package back.
3. If the old version does not accept the newer settings, restore the copy of
   the settings folder. Versions before the AI assistant do not know its
   settings, and may drop them when they save.

Projects are not converted by an update, so nothing has to be changed there.

## Remove

Delete the AppImage, `Lightpad.app` or the program folder. For a source
installation, delete the files listed in `install_manifest.txt`. To remove your
data as well, delete these folders:

| | Settings | Data: recovery drafts, AI chats and checkpoints |
|---|---|---|
| Linux | `~/.config/Lightpad` | `~/.local/share/Lightpad` |
| macOS | `~/Library/Preferences/Lightpad` | `~/Library/Application Support/Lightpad` |
| Windows | `%LOCALAPPDATA%\Lightpad` | `%APPDATA%\Lightpad` and `%LOCALAPPDATA%\Lightpad` |

Recovery drafts can hold unsaved work, so look at **File → Recover Unsaved
Documents…** first. Project settings are in the `.lightpad` folder of each
project. Models belong to the model server and are removed there, for example
with `ollama rm`.
