# File Commander architecture notes

These documents map the codebase and record cross-file invariants or decisions that are difficult to recover from a
local code read. Source remains authoritative for APIs and current feature lists.

## Project shape

File Commander is a cross-platform orthodox dual-panel file manager for Windows, macOS, and Linux; FreeBSD is
best-effort where the Linux implementation works unchanged. The project uses C++23, Qt 6.8+, and qmake.

```
qt-app/, tui/            Qt Widgets and terminal (fcterm) executables
    |
    v
file-commander-core/     controller, panels, filesystem and operations
    ^
    |
plugins/                 dynamically loaded viewers and tools
```

Both front ends reach panels and filesystem objects through `CController`. Native plugins compile against the core
plugin interface, but the core discovers and loads them at runtime rather than linking them. See the top-level
`file-commander.pro` for the current project graph and each project's `.pro`/`.pri` files for its sources.

Every project builds into `bin/{debug,release}`; see [build-ci-deps.md](build-ci-deps.md). `installer/` holds the
per-platform packaging and `extras/win/natvis` the debugger visualizers.

## Vocabulary

| Term | Meaning | In code |
|------|---------|---------|
| side | the left or right half of the window | `Panel` enum value |
| tab | one directory view on a side, owning its directory, history, and list | `CPanel` |
| panel | either of the above depending on context; `CController::panel(side)` returns the side's active tab | `Panel`, `CPanel` |
| panel widget | one side's entire UI, hosting the shared file-list view | `CPanelWidget` |

## Source map

| Area | Start here |
|------|------------|
| Core facade and tabs | `file-commander-core/src/ccontroller.{h,cpp}` |
| One tab's directory state | `file-commander-core/src/cpanel.{h,cpp}` |
| Filesystem entry value (`CFileSystemObject`) | `file-commander-core/src/cfilesystemobject.{h,cpp}` |
| Directory listing type (`FileListHashMap`) | `file-commander-core/src/detail/file_list_hashmap.h` |
| Panel folder listing (`listDirectoryForPanel`) | `file-commander-core/src/panellisting.{h,cpp}` |
| File list sort order and name filter | `file-commander-core/src/filelist/` |
| Recursive traversal (`scanDirectory`) | `file-operations/directoryscan/` |
| Directory change watchers | `file-commander-core/src/filesystemwatcher/` |
| Copy, move, permanent delete | `file-operations/fileoperations/`, dialogs in `file-operations/fileoperationsui/` |
| File and content search | `file-commander-core/src/filesearchengine/`, `qt-app/src/filessearchdialog/` |
| Duplicate files search | `file-commander-core/src/duplicatefinder/`, `qt-app/src/tools/cduplicatefileswindow.{h,cpp,ui}` |
| Main window and command routing | `qt-app/src/cmainwindow.{h,cpp,ui}` |
| Panel UI and file-list MVC | `qt-app/src/panel/` |
| Context menus of files, folders and volumes | `qt-app/src/panel/filecontextmenu.{h,cpp}`; Open With's lookup and launch, and the trash listing, in `file-commander-core/src/shell/` |
| Blocking shell operations | `file-operations/shelloperations/` |
| Process launching and command output | `file-commander-core/src/shell/`, `qt-app/src/commandoutput/` |
| Programs menu | `file-commander-core/src/userprograms/`, `qt-app/src/programseditor/` |
| Terminal UI | `tui/`; see [terminal-ui.md](terminal-ui.md) |
| Native plugin API and loader | `file-commander-core/src/plugininterface/`, `pluginengine/` |
| Shipped plugins | `plugins/viewer/` |
| Build graph | `file-commander.pro`; see [build-ci-deps.md](build-ci-deps.md) |
| Tests | `file-commander-core/core-tests/core-tests.pro`; see [testing.md](testing.md) |

## Invariants to carry into code reading

1. Until controller shutdown, each side owns at least one tab; a tab owns a `CPanel`.
   `CController::panel(side)` returns the active tab, while tab IDs remain stable across reordering.
2. Each UI tab owns a model and a selection model (`CPanelWidget::PanelTab`). A model holds a copy of its rows,
   refilled only while its tab is on screen; only the active tab's models are attached to the shared view. The tab's
   sorting, name filter and selection belong to its `CPanel`; the models show copies.
3. Filesystem items are keyed throughout the core, UI, selection state, and plugin API by their deterministic
   `qulonglong` path hash.
4. Slow work returns to the UI through execution queues or typed events; see [threading.md](threading.md) before
   changing asynchronous code.
5. Filesystem links are entries distinct from their targets. `CFileSystemObject::isLink()` includes symlinks and
   Windows junctions but excludes Windows `.lnk` shortcuts. Recursive operations have stricter
   no-follow/ownership rules described in [core-engine.md](core-engine.md).

## Documentation routing

- [core-engine.md](core-engine.md): core ownership, panel/list invariants, filesystem and operation sharp edges.
- [threading.md](threading.md): executors, queueing, lifetime rules, and concurrency review checklist.
- [notifications.md](notifications.md): the listener interfaces, their delivery threads, and the path from a
  navigation command to the refreshed list.
- [qt-ui.md](qt-ui.md): UI ownership and the model/view boundaries.
- [terminal-ui.md](terminal-ui.md): the Turbo Vision front end, its event loop, terminal input and packaging.
- [tabs.md](tabs.md): the tab feature where core, UI, notifications, and persistence meet.
- [search.md](search.md): the name-filter and content query language the dialog and the engine share.
- [plugins.md](plugins.md): native plugin ABI, proxy, loader, quick-view ownership, and WCX status.
- [process-launching.md](process-launching.md): every way the app starts a process, the command line's shell and
  output panes, and exiting with commands running.
- [persistence.md](persistence.md): settings ownership and session restoration.
- [build-ci-deps.md](build-ci-deps.md): build entry points, CI, and dependency roles.
- [testing.md](testing.md): test suites, what kinds of tests exist, and which components they cover.
- [listing-performance.md](listing-performance.md): measured folder-listing costs per machine, and where the panel's
  listing time goes.
- [filelist-map-performance.md](filelist-map-performance.md): measured costs of the candidate containers for the file
  list map, and why it is `segmented_map`.
- [filestatistics-performance.md](filestatistics-performance.md): measured costs of the parts of a statistics or
  folder size scan.
- [appimage-compression.md](appimage-compression.md): measured sizes and decompression times of the AppImage
  compressors.
- [coding-style.md](coding-style.md): authoring rules.
- [TODO.md](TODO.md), [styling-todo.md](styling-todo.md), [code-review-plan.md](code-review-plan.md), and
  [release-metadata-audit.md](release-metadata-audit.md): process and deferred-work documents.
- [accepted-behaviors.md](accepted-behaviors.md): known edge behaviors and gaps that were accepted; reviews do not
  report them again.
- [planned-refactors/native-paths.md](planned-refactors/native-paths.md): lossless native filesystem paths and
  arbitrary POSIX filename support.
