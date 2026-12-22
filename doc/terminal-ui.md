# Terminal UI (`tui/`)

`fcterm` is a second front end over the core, built on Turbo Vision. It runs in any terminal,
SSH sessions included, and links QtGui only to read images: it never constructs a `QGuiApplication`. It drives the same
`CController` as the Qt app. Logic both front ends need lives in the core, which returns the text to show and the
program to run.

Terminal UI code with no file-manager logic lives in the `terminal-ui-support` submodule, shared with other
applications: the dialogs, the row list, the fields, terminal handling, and the tests' pseudo-terminal. The `tvision`
submodule is nested in it. Its [README](../terminal-ui-support/README.md) has its source map and the Turbo Vision
workarounds it holds.

## Source map

| Area | Start here |
|------|------------|
| Startup, settings, log file | `app/src/main_tui.cpp` |
| Event loop, the two bottom rows | `app/src/ctuiapplication.{h,cpp}` |
| One side: its listing, keys and commands | `app/src/ctuipanel.{h,cpp}` |
| The rows, their columns and the column header | `app/src/ctuifilelist.{h,cpp}` |
| The field histories shared with the GUI | `app/src/ctuifieldhistories.h` |
| Batch rename | `app/src/ctuibatchrenamedialog.{h,cpp}` |
| Colours: the application palette and the panel's | `app/src/ctuipalette.{h,cpp}` |
| Colours: the themes | `app/src/ctuicolourtheme.{h,cpp}` |
| Copy, move, delete | `app/src/ctuifileoperations.{h,cpp}` |
| Find files | `app/src/ctuifinddialog.{h,cpp}` |
| Favorites | `app/src/ctuifavoritesdialog.{h,cpp}` |
| Settings dialog | `app/src/ctuisettingsdialog.{h,cpp}` |
| Folder comparison | `app/src/ctuifoldercomparison.{h,cpp}` |
| The viewer and quick view | `app/src/ctuiviewer.{h,cpp}` |
| The editor, the shell, opening a document | `app/src/ctuiprograms.{h,cpp}` |
| Reading an image; SVG refused | `app/src/rasterimage.{h,cpp}` |
| Tests | `tests/`; see [testing.md](testing.md) |

## Event loop

One thread. Turbo Vision owns the loop and no Qt event loop runs: `CTuiApplication::getEvent` delivers Qt's events and
the controller's UI queue before every Turbo Vision event, so the core's notifications also arrive while a modal
dialog is open.

Enter and Esc in a dialog, and a button press, reach it as an event queued with `putEvent`, which the next `getEvent`
returns. A dialog opened before then would take that event, so a `getEvent` override runs work that can open one only
while `CTuiApplication::hasPendingEvent()` is false. A `getEvent` override that ends its dialog fetches nothing in that
call, or the closing dialog would handle the event.

## Panels

- At start, the left side shows the folder argument, or else the working folder: in the tab already showing it, else in
  the active tab (`CController::showFolderInItsTabOrActiveTab`). The GUI's `--tui` handover passes the argument on.
- Each side is a `CTuiPanel` showing the side's active tab. Switching tabs refills it from that tab's `CPanel`; a tab
  strip shows while the side has more than one tab. It wraps onto up to three rows, past which it scrolls by row to
  keep the active tab in view, or by the mouse wheel; a mark in its last column shows hidden rows. [tabs.md](tabs.md) has the core's side.
- The rows are a copy of `CPanel::committedListing()` in a `SortedFileList`. A refresh of the same view updates it in
  place, so unchanged rows keep their sort keys; a notification carrying changes made in place applies only those. Sorting, the name filter and the selection belong to the `CPanel`, as in
  the Qt UI; the list shows a copy of the selection, refreshed after every change made through the core.
- When the core withdraws a list, the panel empties its rows at once but keeps the old frame on screen briefly, so a
  listing that arrives in time replaces it with no blank frame.
- `CTuiFileList` builds on the module's `CTuiRowList`, not on `TListViewer`: that counts rows in `short`, and a folder
  can hold more.
- The columns are Name, Ext, Size and Date, as many as the panel's width fits. Name and the sorted column always stay.
  `fileListColumns` makes this choice for the rows and for the header above them, so layout decisions by width go
  there. A click on a header title sorts by that column.
- The GUI's info line does not fit half of an 80-column terminal, so the status line splits it: the listing's totals,
  shortened to fit, are centred on its divider row, and its text row shows the selection, or else the current item.

## Colours

- Every colour is a role in Turbo Vision's palette chain: a view's palette entry indexes its owner's palette, up to the
  application palette, which holds the colours. `ctuipalette.cpp` defines that palette in RGB: the module pairs the
  entries of the menus and the dialogs, `ctuipalette.cpp` the rest.
- The colours are in the xterm 256-colour cube or grey ramp, so they look the same on 256-colour and true-colour
  terminals. Exceptions are marked in `ctuicolourtheme.cpp`: single off-palette colours, and true-colour themes. Turbo Vision
  rounds them to the nearest palette colour on a 256-colour terminal. Terminals with fewer colours are not targeted.
- Turbo Vision uses true colour only when `COLORTERM` is `truecolor` or `24bit`. SSH does not pass it on by default:
  `SetEnv COLORTERM=truecolor` in the client's SSH config does, where the server's `AcceptEnv` allows it.
- The panel's own roles follow Turbo Vision's entries in the application palette; `CTuiPanel`'s palette maps them.
  New panel roles go into `PanelPaletteEntry` and its colour table.
- The hint row and the key bar have their own roles after the panel's: Turbo Vision's status line shares the menus' roles.
- A colour theme's `ThemeParameters` hold one colour per kind of thing on screen; the menus' and the dialogs' are its
  `stock` member, the module's `StockColours`. `applicationPaletteFor` pairs them into the application palette's
  entries, so a new palette entry is written once for every theme. View > Theme lists the themes and shows the one
  under the cursor on the whole screen; the choice is the terminal UI's own setting.
- A theme can put the file list's rows on bands of alternating background, of a height it chooses. It can also give
  the column header a background and uppercase titles, and the status line a divider line and a colour for its values.

## Commands

- Every panel action is a command, carried out in `CTuiPanel::runCommand`. The menus (`CTuiApplication::initMenuBar`)
  bind the keys, and see them before the focused view does.
  - Exceptions: the panel binds the keys a text field uses, so that the filter line still receives them. The application
    binds Tab, which switches panels.
  - The key bar binds F10, which opens the menus, and Alt+1 to Alt+9, which share one menu item. Its other items run
    their commands on a click only. The hint row binds no keys.
  - A menu, its frame included, must stay within 22 rows: Turbo Vision moves a taller one up over the menu bar of an
    80x24 terminal.
- Copy, move and delete build their requests with the core's `fileoperationlaunch` and run on the same engine as the
  Qt app; [core-engine.md](core-engine.md) has the deletion backends. The progress dialog opens only for an operation
  that outlasts a short delay, counted again from each answered question, or that has work left after one. A trash
  that refuses items offers them for permanent deletion.
- Find files (Alt+F7) runs the core's `CFileSearchEngine` with the GUI's fields, options and settings keys. The dialog
  takes the results from a `CFileSearchResultsBuffer` in its `getEvent`, at most every 100 ms, into a `SortedFileList`
  it draws with the panel's columns in its own colours: `CTuiFileList` takes its colours from the panel window's palette.
  The results start in arrival order, with the cursor following the newest one until the user moves it elsewhere. A click
  on a column title or the panel's sort keys (Ctrl+F3 to Ctrl+F6) take a column through ascending, descending and arrival
  order. The end of a search moves the focus to the results unless the user acted during it. The application keeps the
  dialog, so its last results show again; closing it stops a running search. On a narrow desktop its options and buttons
  reflow, and below its minimum size the desktop clips it.
- Favorites (Ctrl+D) and the folder history (Alt+F12) are the GUI's: the core's `CFavoriteLocations` and
  `CController::recentFolders`.
- File comparison is the GUI's: the core's `filesToCompare` and `fileComparisonResultMessage` pick the files and word
  the messages, and `CFileComparator` compares them behind `waitWithProgressDialog`.
- Folder comparison runs the core's `CFolderComparison` on the two panels' folders. The application keeps the last
  result, and the command lists it again while each panel shows its compared folder or one below it.
- Occupied space (Ctrl+L) runs the core's `CFileStatisticsScan`, behind the progress dialog that folder comparison
  also uses (`waitWithProgressDialog`).
- Batch rename (Shift+F2: the GUI's Ctrl+M is Enter on many terminals, see Terminal input) renders the core's
  `CBatchRenameSession`. Turbo Vision reports no edit, so the dialog compares the rules after every event. The renaming
  runs on the core's `CBatchRenameRun`, behind `waitWithProgressDialog`; cancelling pauses it and asks first.
- A dialog button that Enter presses, or that does what Esc does, has no hot key (`DialogSpec::defaultButton`,
  `DialogSpec::escapeButton`).
- Dialog buttons are the module's `CTuiButton`, never `TButton`: its README has the reason.
- A field's history is shared with the GUI's field through its settings key. Turbo Vision keeps every field's history in
  one block, which `main` enlarges before the application allocates it.
- The viewer (F3) reads the whole file, as the GUI's text viewer does. It decodes with `QStringDecoder` alone, so a
  legacy code page other than the system's is not detected. Its keys, find options, find history and line wrap setting are the GUI text viewer's.
- Quick view (Ctrl+Q) is a window over the other panel, showing the file under the active panel's cursor. Neither the
  window nor the panel under it takes the focus, so it scrolls by the mouse only. It reads at most 20 MiB of a file's text
  and bytes.
- The viewer and quick view show a file as an image when it has the extension of an image type Qt reads and its content
  decodes as an image of any type. The image is read whole from the file, on the UI thread.
  - A cell shows two pixels, one above the other: `▀` in the upper pixel's colour on the lower one's. With cells about
    twice as tall as wide, the pixels come out square.
  - The image is shrunk to fit, never enlarged. A 256-colour terminal gets the pixels rounded to its palette.
  - Keys 1 to 6 show the file's text or bytes instead. Key 7 shows the image, decoding any file whatever its extension.
- The hint row and the key bar show the items of the top view's help context: the viewer's while it is open.
- Editing, opening a document and running a program: see [process-launching.md](process-launching.md).
- The module's `copyToClipboard` sends a copy over SSH to the terminal (OSC 52), to reach the clipboard of the
  computer the user types on. Elsewhere Turbo Vision chooses, trying the local clipboard tools first. Neither path
  reports whether the copy arrived.

## Settings and logging

- The terminal UI shares the GUI's settings, tabs included: see [persistence.md](persistence.md).
- View > Settings edits the GUI settings that apply in a terminal. Some others have terminal counterparts outside the
  settings: the colour theme (View > Theme), and environment variables for the editor and the shell
  ([process-launching.md](process-launching.md)).
- `--settings-dir <folder>` keeps the settings in an INI file under that folder; the tests use it.
- Qt's messages go to `file-commander-tui.log` in the temporary folder: stderr would draw over the screen.

## Terminal input

- Turbo Vision turns on win32-input-mode, which breaks keys over SSH from Windows Terminal. `disableWin32InputMode`
  turns it off at start and in `CTuiApplication::resume()`.
- Turbo Vision takes a burst of text keys for a paste, Enter and Tab included, and an input line inserts an Enter or
  Tab inside a paste as a space. A paste ends at the first key that is not text, so scripted input follows its text
  with End.
- Which Ctrl combinations arrive depends on how the terminal encodes keys:
  - The Windows console: all of them, decoded from the scan code. Ctrl+Alt is lost on layouts with AltGr.
  - A terminal with an extended keyboard protocol that Turbo Vision requests at start (XTerm's modifyOtherKeys, Kitty's,
    far2l's): all of them.
  - Any other terminal sends control bytes. Ctrl+H, Ctrl+I, Ctrl+J, Ctrl+M and Ctrl+[ arrive as Backspace, Tab, Enter,
    Enter and Esc; Ctrl+Shift+letter as Ctrl+letter; Ctrl+digit and most Ctrl+punctuation not at all.
- Ctrl+C, Ctrl+Z, Ctrl+S and Ctrl+Q arrive as keys: Turbo Vision turns off the terminal's handling of them.
- Ctrl+C acts as Esc in a modal view and in the filter line. Elsewhere it exits.
- The terminal emulator's own shortcuts never arrive, such as Windows Terminal's Ctrl+Tab, Ctrl+V and Ctrl+Shift+D (hence
  Alt+I for the GUI's Ctrl+Shift+D). Inside tmux, its prefix key (Ctrl+B by default) does not arrive either.
- Ctrl+letter other than H, I, J and M therefore arrives on every terminal, unless the terminal emulator binds it.

## Build and packaging

- `terminal-ui-support` builds as two static libraries: its own code, and the `tvision` submodule nested in it.
  `app.pro` takes their include paths and link lines from `terminal-ui-support.pri`, and `tests.pro` compiles the
  module's test harness through `test-harness.pri`. Unix needs ncursesw; macOS links the system ncurses.
- `fcterm` ships beside the GUI executable: in the Windows installer, in the macOS app bundle and in the Linux
  AppImage. On Linux it also ships alone, as `fcterm.AppImage` (`fcterm.arm64.AppImage` on ARM). `CI.yml` holds the
  packaging steps.
- QtGui cannot load without the GL, X11 and font libraries, which linuxdeploy leaves to the host and a server lacks.
  `installer/linux/bundle_fcterm_host_libraries.sh` gives `fcterm` its own copies in both AppImages; the GUI executable
  keeps the host's, which must match the graphics driver. The copies are only loaded, never used: without a
  `QGuiApplication` no platform plugin loads and no font is read.
- SVG is refused: QtSvg lays out text through the font database, which aborts the process without a `QGuiApplication`.
- `installer/linux/remove_gui_plugins.sh` removes from `fcterm.AppImage` the plugins linuxdeploy deploys for any QtGui
  user: the platform plugins with their themes and GL integrations, the input contexts, and the SVG image plugin.
- On Linux and macOS, the GUI executable hands over to `fcterm` for `--tui`, and on its own where it has no screen: Linux
  without a display, macOS over SSH (`terminalUiRequested` in `qt-app/src/main.cpp`). Windows has no handover: a GUI
  program cannot run in the console it was started from. In the AppImage, `installer/linux/AppRun` makes the same
  choice first, since the GUI executable cannot start without the system's X11 and GL libraries.
