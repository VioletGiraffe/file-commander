# Build, CI, and dependencies

## Build system: qmake

`file-commander.pro` is the authoritative project graph; each project `.pro` and included `.pri` file lists its
sources and platform branches. `global.pri` holds all shared compiler configuration; project files add only
project-specific flags. The supported floor is Qt 6.8+ with a C++23-capable compiler. Windows builds are x64 with
the newest MSVC installed: qmake gates the compiler flags and the `PlatformToolset` it writes into the projects on
the `cl` it probes, and the build takes the toolset from there. Pinning an older toolset therefore also means
putting a matching `cl` in front of the probe.

qmake caches its compiler probe in `.qmake.stash`, one per subproject build directory, and also finds one by
searching upward. A stash written under a different toolchain pins that toolchain's version and include and library
paths, so the test scripts delete every one under the repository before each qmake run; do the same by hand when
building outside them after a compiler upgrade.

The libraries are static. Core, the plugin API and the file-operation libraries reach their consumers through
manifests that add the library, its link dependencies and their include paths: `file-commander-core/core.pri`,
`file-commander-core/pluginapi.pri`, and `file-operations/libraries/fileoperations.pri` / `fileoperationsui.pri`. A
new link dependency goes into the manifest. The other libraries' dependencies are listed by each consumer.

The core builds with QtCore alone. The plugin interfaces (`src/plugininterface/`), the plugin engine and the thumbnail provider
(`src/pluginengine/`) need QtGui and QtWidgets, so they build as the separate `pluginapi` library
(`file-commander-core/pluginapi/`), linked by the application and the plugins.

A manifest must follow the `LIBS` of whatever links against it: GNU ld resolves static libraries in command-line order.

Every project outputs to `bin/{debug,release}`: the executable, the static libraries, and the plugin libraries. A
dev build therefore already has the plugins beside the executable, where the plugin loader looks. `build/` holds
intermediates.

`scripts/build_app.bat` and `scripts/build_app.sh` build the application, its plugins and the terminal UI: release
by default, debug with `-Configuration debug` / `debug`. They find the Qt kit as the test scripts do. Development
iterations build debug; build release only for a specific reason.

## CI

`.github/workflows/CI.yml` is the source of truth for the current matrix, tool versions, packaging, smoke test,
test invocation, and release workflow.

## Tests

See [testing.md](testing.md): suite layout, kinds of tests, coverage by component, and CI triggers.

## Dependencies

### Submodules

`.gitmodules` is authoritative for the current set and repository URLs.

| Submodule | Role |
|-----------|------|
| **qtutils** | Qt settings, widgets/dialog helpers, history, natural sorting, and string helpers, plus `CImageViewerWidget`, the pan/zoom image view behind the image-viewer plugin. |
| **cpputils** | Assertions, threading/execution queues, compiler helpers, and general C++ utilities. |
| **cpp-template-utils** | Header-only template/metaprogramming + container algorithms + preprocessor helpers. |
| **thin_io** | Cross-platform native file I/O and metadata used by core filesystem and operation code. |
| **file-operations** | Copy, move and permanent-delete engine, directory scanning, folder comparison and shell operations (`fileoperations` library), plus their progress and decision dialogs (`fileoperationsui`). Core and everything linking it link `fileoperations`. |
| **text-encoding-detector** | Detects text encoding of bytes -> QString. Backs the text-viewer plugin. |
| **code-editor** | `CodeEditorWidget`: a plain-text editor with line numbers and syntax highlighting, built on a vendored copy of KDE's syntax-highlighting library, `TextFileEditor`, a complete editor of one file around it, and `TextEditorWindow`, its window. The app's built-in editor and the text-viewer plugin's source view. |
| **image-processing** | SIMD image resizer. Linked only by the application, which scales icons and thumbnails with it; plugins scale images through `CPluginProxy`. Qt-free itself; Qt consumers include its header-only `resize/qimage_resize.h` bridge. |
| **image-metadata** | JPEG header traits, EXIF and embedded metadata parsing, without an image library. The image-viewer plugin's info dialog reads JPEG traits, EXIF and the embedded ICC profile with it, and shows its metadata rows. |
| **github-releases-autoupdater** | Update check + download for GitHub-release-distributed builds (Windows-installer focused). |
| **terminal-ui-support** | The terminal UI's code that holds no file-manager logic, and the pseudo-terminal harness of its tests. Nests the **tvision** submodule, Turbo Vision, and builds it with `tvision-lib/tvision-lib.pro`, not with its own CMake. |
