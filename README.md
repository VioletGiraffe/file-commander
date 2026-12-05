# File Commander

File Commander is a cross-platform orthodox dual-panel file manager with plugin support. Windows is the primary
target; macOS and Linux are supported; FreeBSD support is best-effort where the Linux implementation works unchanged.

![Windows screenshot](https://github.com/VioletGiraffe/file-commander/blob/gh-pages/screenshots/Windows/Arcade.png?raw=true)

## Features

- **Two panels with tabs.** Every tab keeps its own sorting, columns and name filter (Ctrl+F). The path bar has a menu
  of subfolders at each level, and favorite folders are on Ctrl+D.
- **Copy, move and delete** (F5, F6, F8). Conflicts are listed before the operation starts, a running operation can be
  paused or cancelled, and links are copied as links. F8 moves items to the trash; Shift+F8 deletes them for good.
- **Batch rename** (Ctrl+M) with a live preview and undo.
- **File search** (Ctrl+Shift+F) by name and by contents, with regular expressions and excluded folders. The results
  can be sent to a panel and handled there like the files of one folder.
- **Viewers** on F3, or in the other panel as a quick view (Ctrl+Shift+Q): images, animated GIF and WebP included;
  text with syntax highlighting, or as hex, HTML or Markdown; CSV tables.
- **Text editor** on F4, with syntax highlighting. An external editor can take its place.
- **Folder tools**: all files below a folder in one list (Ctrl+B), occupied space and the largest files (Ctrl+L),
  folder sizes (Space), comparison of two folders, or of two files by contents.
- **Command line** with an output pane for the programs it runs, a terminal in the current folder (Shift+F2), and a
  Programs menu for your own commands, which take the selected files and the panels' folders as arguments.
- **Context menus with useful actions**: Explorer's context menu on Windows; Open With, file properties and Eject on Linux and
  macOS.
- **Themes**: a good selection of different looks, light and dark. Different themes change more than just colors - check them all and see what you like!
- **[Terminal UI](#terminal-ui)**: the same file manager in a terminal, working both locally and over SSH.
- **Plugins**: you can write your own. [doc/plugins.md](doc/plugins.md) describes the interface.

[FEATURES.md](FEATURES.md) lists every feature, including the many small ones that are easy to miss.

## Download

[Get the latest release](https://github.com/VioletGiraffe/file-commander/releases/latest): an installer for Windows
(x64, compatible with arm64), a DMG for macOS (Apple silicon only, macOS 14.4 or later), AppImages for Linux (x64 and ARM64).

## Terminal UI

Every package includes `fcterm`, a terminal UI over the same core. Run it directly, or on Linux and macOS start File
Commander with `--tui`. File Commander also switches to it by itself on Linux without a display and on macOS over
SSH. On Linux, `fcterm.AppImage` is the terminal UI alone, a lighter download for machines without a desktop.

`fcterm [folder]` opens the folder, or the working folder without one, in a tab on the left side, and `--tui [folder]`
passes it on.    
It has a ton of color themes too!

![TUI screenshot](https://github.com/VioletGiraffe/file-commander/blob/gh-pages/screenshots/terminal/Strata.png?raw=true)

## Issues

See [known bugs](https://github.com/VioletGiraffe/file-commander/labels/bug) or
[report an issue](https://github.com/VioletGiraffe/file-commander/issues/new).

## Building

The repository uses submodules. After cloning, use the usual git incantations to materialize the submodules, or run `update_repository.bat` on Windows or `update_repository.sh` on
Linux/macOS.

Requirements: a C++23-capable compiler and Qt 6.8 or newer.

`scripts/build_app.bat` (Windows) and `scripts/build_app.sh` (Linux, macOS) build the release configuration into
`bin/release`, or the debug one with `-Configuration debug` / `debug`. They take the Qt kit from `QT_ROOT_DIR`, or from a
git-ignored `scripts/local-env.ps1` / `local-env.sh`; on Linux and macOS a `qmake` on PATH also works.

- Windows: Visual Studio 2022 or later. Run `qmake -tp vc -r` to generate the solution for the IDE.
- Linux: the terminal UI needs the ncursesw development package (`libncurses-dev` on Debian and Ubuntu).
- macOS: open the project in Qt Creator, or run `qmake -r -spec macx-xcode` for an Xcode project.

The [CI workflow](.github/workflows/CI.yml) is the reference for supported build and test commands.
