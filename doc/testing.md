# Tests

The project files are authoritative for the current test set; this is the map. Every suite uses Catch2.

## Layout

`file-commander-core/core-tests/core-tests.pro` builds every suite, including the ones that live next to the code they
test:

- `file-operations/tests/`: the file-operation engine, its dialogs, and folder comparison; also the transfer benchmark,
  documented in `file-operations/doc/testing.md`.
- `qt-app/gui-tests/fileoperations/`: launching file operations from the UI.
- `qt-app/gui-tests/filelist/`: the file-list model, and the Linux thumbnails: cache lookup and thumbnailers.
- `qt-app/gui-tests/clipboard/`: pasting the clipboard as a new file.
- `plugins/viewer/csvviewer/tests/`: the CSV viewer.
- `plugins/viewer/folderviewer/tests/`: the folder viewer.
- `plugins/viewer/textviewer/tests/`: the text viewer.
- `qtutils/tests/`: qtutils' widgets.
- `tui/tests/`: the terminal UI. It drives the real `fcterm`, so `core-tests.pro` builds `fcterm` too.

`file-operations/test-utils/` holds the shared helpers: temporary folder generation, random data, link creation, Qt/Catch2
glue. Every suite links `catch2_runner` (`cpp-template-utils/3rdparty/catch2/`), Catch2's implementation compiled once
for all of them.

The suites link the core and file-operations libraries, built in the same tree. The GUI suites also compile the
application sources they test, listed in their `.pro`; the application itself is not built. A passing run says nothing
about a source no suite lists, most of `qt-app/src` for one: it is not even compiled.

## Running them

`scripts/run_tests.bat` and `scripts/run_tests.sh` build `core-tests` and run every executable, then report which
suites failed. The Windows logic lives in `run_tests.ps1`, which the batch file starts; it takes named parameters,
while the shell script takes the same options as positional keywords, in the order listed here:

| | Windows | macOS, Linux |
|---|---|---|
| Debug configuration | `-Configuration debug` | `debug` |
| Build without running, run without building | `-BuildOnly`, `-NoBuild` | `build`, `nobuild` |
| Include the slow cases | `-All` | `all` |
| Leave out suites, by executable name | `-Skip tui_test,shell_test` | `skip tui_test,shell_test` |
| One suite, plus arguments for it | `-Suite panel "[panel][history]"` | `panel "[panel][history]"` |
Every suite and its default filter live in one table at the top of each script. Each suite runs with Catch2's
`--warn NoTests`, so a filter that matches nothing fails instead of reporting success. The widget suites run
offscreen on Windows unless `QT_QPA_PLATFORM` is already set, and on Linux without a display server.

CI drives the same scripts: it builds with `-BuildOnly`/`build`, provisions the RAM disks and second volumes the
environment-gated tests need, then runs with `-NoBuild`/`nobuild`. Its seeded repeat runs select one suite, so
each platform's executable path stays in the script. `tui_test` runs in a step of its own.

Without `all`, the slow generated-data cases are excluded; `file-operations/doc/testing.md` lists them.

To run on FAT32 or exFAT, point `TEMP` and `TMP` at the volume: every test works in a `QTemporaryDir`.

Tests that need what those filesystems lack skip themselves there: links everywhere, and on POSIX also FIFOs,
sockets and permission bits (`filesystemHasNoLinks()`, `filesystemIsFatFamily()`).

CI runs every suite but `tui_test` this way on an exFAT and a FAT32 volume, on each platform. Linux skips exFAT, with a
warning, while the runner's kernel has no `linux-modules-extra` package in the archive.

`filelist_test`'s `[timing]` cases run only when named. They print:

- what an in-place model update costs against a reset, which is where the model's reset threshold comes from;
- what the UI thread spends on a refresh that changed one file in a flattened listing: the panel's copy, the GUI model's update and the terminal UI list's update, each against applying the one change in place;
- what applying a number of changes in place costs against a refill with every row, from one change to an eighth of the rows;
- what removing the items under folders that left a flattened listing costs, which the panel does under its list mutex;
- what one name filter change costs, with and without a view;
- what the collator's sort costs by string and by sort key, and the memory of the keys and of a model beyond its rows.

The scripts take the Qt kit from `QT_ROOT_DIR`, or from a git-ignored `local-env.ps1`/`local-env.sh` beside them;
the shell script also falls back to a `qmake` already on PATH.

## Kinds

| Kind | Where |
|------|-------|
| Unit tests of pure logic | parsers, path handling, placeholder expansion, name filters |
| Integration tests on the real filesystem, in generated temporary trees | file operations, comparison, panels, search |
| Randomized runs, reproducible by `--std-seed <seed>` | `fileoperations_test`, `foldercomparison_test`, `filelist_test` |
| Fault injection through `operationtesthooks`, compiled out of production builds | file operations |
| Coverage needing a filesystem capability: skipped where absent, required where its `FILE_OPERATIONS_TEST_*` variable is set | cross-volume (the variable also names the volume), case-sensitive volume, symlinks |
| Headless widget tests, runnable under `QT_QPA_PLATFORM=offscreen` | file-operation dialogs and prompts, the file list view, the find bar's searches |
| Launch smoke test: the deployed release binary with `--test-launch=N`, the Qt install off its search paths, failing unless the N plugins the build produced all load; the AppImage both under Xvfb and under a headless Weston, the latter also failing on a Wayland integration plugin that does not load; `fcterm --test-load-image` on the deployed build, on macOS also through a link outside the bundle, and in both AppImages inside a Debian container without GL, X11 or font libraries | CI build job, every platform |
| Check that the exe does not need AVX: `.github/check_avx_functions.ps1` fails if the linker kept an AVX copy of a shared inline function from the resizer's objects | CI build job, Windows |
| Screenshots for manual review, not a gate: one per theme, one polarity of a pair that differs only in colours; the AppImage under Xvfb with Breeze icons; on macOS, `screencapture` of the screen; zipped, linked from the job summary | CI build job, Linux x64 and macOS |
| End-to-end terminal UI tests: `fcterm` in a pseudo-terminal, given keys and mouse clicks and read back as screen text | `tui_test` |

## Coverage by component

| Executable | Component |
|------------|-----------|
| `fileoperations_test` | File-operation engine: copy, move, delete, staged copy, destination and name resolution, cross-volume, hostile names |
| `foldercomparison_test` | File content and folder comparison |
| `fileoperationsui_test` | File-operation dialog and decision prompt |
| `fso_test` | `CFileSystemObject`'s rules on entries built in memory: name split, type, hidden, executable, links, `[..]` |
| `fso_test_high_level` | `CFileSystemObject` on the real filesystem: path semantics, name split, hidden and executable entries, links; the panel listing and its `[..]` |
| `panel_test` | `CPanel`: navigation, history, current item, content access, selection, refresh notifications, lifetime, a flattened view's watched changes. The file list rules: sort order, display name, name filter language. `CDirectorySnapshotPoller` |
| `controller_test` | `CController`'s tabs: saving and restoring them, tab ids, which tab is active after a move or a close. `CFavoriteLocations`: its rules, saving and loading, and the format of earlier versions |
| `filesearchengine_test` | Search engine: name filters, content search, engine behavior. `CDuplicateFinder`: which files form a set, links, unreadable files, cancellation. Marking duplicates and the check before deleting them |
| `batchrename_test` | `CBatchRenameSession`, the batch rename dialog's model: the preview's states, applying and undoing, the saved options |
| `filecomparator_test` | `CFileComparator` and `CFolderComparison`, the comparisons the front ends run in the background |
| `filesystemhelpers_test` | Path quoting, shell word splitting, device lookup for a path, the background folder statistics scan and folder availability check |
| `userprograms_test` | Programs-menu placeholder expansion |
| `shell_test` | `CShellCommand` on real commands: output, exit code, working folder, escape sequences, termination. Which command lines launch without the shell (Windows); the detached launch's command lookup (Linux, macOS). The applications that open a file (macOS). The trash folders and what emptying them deletes (Linux) |
| `xdgapplications_test` | The applications freedesktop.org entries and MIME associations register for file types, and their command lines; on fixture folders. The lookup by the files' MIME types; a launch (Linux, macOS) |
| `fileoperationlaunch_test` | File-operation launch: destination intent, the confirmation field's prefill, request construction, deletion backend |
| `fileoperations_gui_test` | Launched operations routed to the dialog or the native shell, end to end |
| `filelist_test` | File list from `qt-app/src`, on rows built in memory: the model's display, filtering, lookups, row-by-row updates and changes applied in place under Qt's model contract; the details view's rename editor and scroll position through updates; the flow view's layout and navigation keys in both arrangements, its position through a reflow, and the tiles' rename editor. `CDuplicateSetsModel`: sorted insertion, the current row through additions, sorting and removals, marks. On Linux and FreeBSD, qtutils' `systemThumbnail` with a freedesktop.org thumbnail cache and a scripted thumbnailer built in a temporary folder. `CThumbnailProvider`: every request with a callback is answered once |
| `clipboard_test` | Pasting the clipboard as a new file: the formats each shortcut offers for each kind of clipboard content, the files saved in each format |
| `csvviewer_test` | CSV viewer: parser, table model, comment list model |
| `folderviewer_test` | Folder viewer: the summary of a folder's contents, which files the thumbnail grid shows, which README is chosen and how it is decoded, and the scan and order of the largest items |
| `textviewer_test` | Text viewer: reading parts of a file, decoding parts of a text in any encoding, and detecting a large file's encoding from samples. `CTextViewer` with a file too large to load: the encoding, the View menu, the place in view, and releasing the file |
| `qtutils_test` | The find bar's searches: counting matches in steps and stepping through the counted ones, in `CLightningFastViewerWidget` and in a text edit's search interface, the latter checked against `QTextDocument::find`. Searching content in blocks and in the background, and the find bar and the hex view on top of it. `CLightningFastViewerWidget`'s columns without word wrap: scrolling, clicks and the drawn text. `CWrappedText`: where lines are wrapped. `CPagedText`, and the viewer on top of it: a text read a page at a time has the lines of the same text held whole, and scrolls, selects, searches and numbers its lines as it does. HTML to Markdown: each supported construct, escaping, the fallback to Qt's writer, the round-trip check. Markdown import: no text is lost after an unclosed HTML tag. `CExactSizeIconEngine`: the painted pixels at several screen scales, checked against one direct scale of the original, and the memory it reports. Image scaling: the filter chosen, and the use of the application's scaler. `CImageViewerWidget`: the filter for animated and still images. `CHeaderSortMarkStyle`: where a sorted column's title ends |
| `code_editor_test` | `CodeEditorWidget`'s syntax highlighting: which lines are colored and when, and that any edits give the colors of the resulting text; which texts are slow to show |
| `tui_test` | Terminal UI: the status rows, the menus, activating a row by double click, tabs, the start folder, the column header and the columns a narrow panel keeps, the file commands and their dialogs, selection by pattern and by extension, finding files by name and by contents, sorting the results and going to a result, batch renaming and its undo, occupied space and each folder's size, favorites and the folder history, all files below a folder, jumping to the first file, folder comparison, the viewer's encodings, wrapping, hex, search and images, quick view, copying paths over SSH, hidden files, the settings dialog and the settings it edits, installing the `fcterm` command (Linux), and handing the terminal to the editor, a program and the shell. Called directly, not through `fcterm`: an image's glyphs and colours, its Sixel form, loading images in the background, and reading the terminal's answers |

`tui_test` runs `fcterm` through `forkpty`, or ConPTY on Windows, with its settings in the test's temporary folder
(`--settings-dir`) and, on Unix, `HOME` there too. The editor is the test executable itself, started with
`--record <file>`: it writes its working folder and arguments to the file. With `--print-then-sleep <text>` it stands
in for a long-running program. A test waits for what the screen shows, never for a fixed time.
The status line's sizes follow the machine's locale (`QLocale::formattedDataSize`), so a test matches a size's number, not its unit.
Turbo Vision writes each screen update row by row, top to bottom, and the test can read it in several pieces. So a
test waits for the last text of an update it will check (the lowest row, the rightmost on that row) before it reads
the text above it. A check that something did not happen first sends a later input with a visible effect and waits
for that effect: fcterm handles input in order.
After Esc, a test waits for its effect (a dialog or the viewer closed) before sending the next key. On POSIX, Turbo Vision
reads an Esc that arrives together with the next key as Alt on that key. Windows input does not have this ambiguity,
so only the macOS and Linux CI jobs catch a missing wait.

No suite covers a launch that opens a window (programs, terminals), volume enumeration, the GUI's favorites, settings other than the tabs', the favorites, the batch rename options and the terminal UI's settings dialog, the GUI outside file operations and the
file list, or anything of the plugins beyond what the table says. The `cpputils`, `cpp-template-utils`, `thin_io`,
`image-processing`, `image-metadata` and `text-encoding-detector` submodules have their own suites, which this project neither builds
nor runs. After a `thin_io` or `image-metadata` change, run its `scripts/run_tests.bat` (or `.sh`) as well.

## Listing benchmark

`listing_benchmark` times listing one folder four ways: `QDir` with the panel's filters, `thin_io::list_directory`
with basic and with full detail, and `listDirectoryForPanel`, the panel's own listing. `core-tests.pro` builds it with
LTO, as the application is built; the test scripts never run it. `--help` lists the options. The results: [listing-performance.md](listing-performance.md).

- `--generate <root>` creates flat folders of 1k, 10k and 100k entries once, to be reused. The files are empty: content
  does not affect a listing.
- `listing_benchmark.ps1`, beside the benchmark's source in `file-commander-core/core-tests/listing-benchmark`, owns the
  VHDX volumes the timings run on, and needs an elevated prompt; start it through
  `powershell -ExecutionPolicy Bypass -File`. `-Setup` creates a fixed 512 MB VHDX per disk and generates the folders on
  it. `-Warm` and `-Samples N` mount it read-only and time every folder on it, passing trailing arguments on to the
  executable.
- Warm: the variants alternate after untimed rounds; the panel listing's memory per entry is reported too, where the
  allocator exposes it. Any folder can be timed by passing it to the executable directly.
- Cold: the executable's `--cold` runs a remount command before every single listing, which discards the volume's
  cache. Each script supplies its own (`-Remount`, `remount`).
- `listing_benchmark.sh`, beside it, is the Linux counterpart, taking positional keywords: `generate` and `warm` need no
  privileges, `cold <image> <samples>` creates an ext4 image and mounts it afresh for every listing, as root. Its loop
  device uses direct I/O, since unmounting does not drop the page cache holding the image file itself.
- Confirm cold numbers are cold before trusting them: the first listing after a remount must read from the disk
  (Resource Monitor's Disk tab, `iostat`), and a folder must list slower from an HDD than from an SSD.
- The drive's own cache survives a remount, so some cold samples are partly served from it. The executable shuffles
  the order every round, so these hits land on random variants.
- Entry counts differ by design: `thinio` and `thiniofull` list no `[..]`. A `panel` count below `qt` means entries
  the panel dropped.

## File list map benchmark

`filelist_hashmap_benchmark` times candidate containers for `FileListHashMap` on the work one listing does to it; the
source's header lists the phases. Entries are built in memory, so no folders are needed. It is built like
`listing_benchmark` and never run by the test scripts; `--help` lists the options. A summary follows: every
candidate's total at every size, against `FileListHashMap`, with and without `reserve`. The results:
[filelist-map-performance.md](filelist-map-performance.md).

- Every sample covers at least 256k entries, batching small maps. Candidates run in a new shuffled order every round.
- Heap figures count the container's own allocations only: the path strings are shared by every candidate.
- One thread runs everything, whereas the application copies the values on the UI thread after a worker built the map.
  Small maps are therefore warmer in cache here than in the application.
- The default sizes up to 1M entries need about 0.5 GB of memory.

## File statistics benchmark

`filestatistics_benchmark` times `calculateStatsFor` on three trees: a large one, a narrow chain, and many small
folders sized at once on a pool the size of the statistics pool. It splits a one-thread scan into its parts, and times
a copy of the scan with each part replaced in turn; the source's header lists the cases. It is built like
`listing_benchmark` and never run by the test scripts; `--help` lists the options. The results:
[filestatistics-performance.md](filestatistics-performance.md).

- `--generate <root>` creates the trees once, about 108k files. The files are under 600 bytes, so NTFS keeps them in
  the file records.
- Every copy of the scan is checked against `calculateStatsFor` before timing, and the run stops on a difference. A
  change to the scan in `filestatistics.cpp` needs the same change in the copy.
- The cases that scan on several threads vary by up to 15% from run to run on a 2-core machine: compare runs, not single samples.

## CI

CI runs the test job only when a changed file matches the `changes` job's path filter in `CI.yml`. A new test, or a
source it compiles, outside the filtered paths needs its path added there, or changing it never triggers the tests.
