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
| An image as glyphs and colours | `app/src/imagecells.{h,cpp}` |
| Reading images and making their pictures in the background | `app/src/imageloader.{h,cpp}` |
| An image in Sixel; whether the terminal has it | `app/src/sixelimage.{h,cpp}`, `app/src/terminalgraphics.{h,cpp}` |
| Tests | `tests/`; see [testing.md](testing.md) |

## Event loop

One thread. Turbo Vision owns the loop and no Qt event loop runs: `CTuiApplication::getEvent` delivers Qt's events and
the controller's UI queue before every Turbo Vision event, so the core's notifications also arrive while a modal
dialog is open.

A `getEvent` override runs work that can open a dialog only while `CTuiApplication::hasPendingEvent()` is false: the new
dialog would take the event queued with `putEvent`. The module's README has the rules for such events.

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

- Every colour is a role in Turbo Vision's palette chain, which the module's README explains. `ctuipalette.cpp` defines
  the application palette in RGB: the module pairs the entries of the menus and the dialogs, `ctuipalette.cpp` the rest.
- The colours are in the xterm 256-colour cube or grey ramp, so they look the same on 256-colour and true-colour
  terminals. Exceptions are marked in `ctuicolourtheme.cpp`: single off-palette colours, and true-colour themes. Turbo Vision
  rounds them to the nearest palette colour on a 256-colour terminal. Terminals with fewer colours are not targeted.
- True colour depends on `COLORTERM`, which SSH does not pass on by default: see the module's README.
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
  decodes as an image of any type.
  - `CImageLoader` reads the image and makes its picture, in glyphs or in Sixel, on a thread. The views poll it on every
    pass of the event loop. Until the picture is ready, the last file's contents stay; a file's bytes are read only once
    they are to be shown.
  - A new request replaces the view's last one, so the images that the cursor passes in quick view are not read. The UI
    never waits for the thread, except to exit: Qt cannot stop reading an image.
  - Each cell gets the block glyph and the two colours closest to its part of the image: half blocks, eighth blocks and
    quadrants. The glyph is chosen by distance in OKLab, and each colour is an average in linear light.
  - A shrunk image is sharpened by brightness before the glyphs are chosen, less in busy areas and not at all in texture,
    where sharpening reads as noise. Texture is told from an edge by brightness that keeps rising and falling: across an
    edge it changes once. The error left by the closest glyph does not tell them apart: a clean diagonal leaves a large one.
  - The classic Windows console gets half blocks only: Consolas, Lucida Console and Courier New lack the others, and
    Windows draws a box for a missing glyph. The console is recognized by its window's class, which is undocumented.
  - The image is shrunk to fit, never enlarged: at full size a pixel is one column wide and half a row tall, which is
    square with cells twice as tall as wide. A 256-colour terminal rounds the colours to its palette.
  - On a terminal with Sixel, a shrunk image is drawn in real pixels instead: see "Sixel images" below.
  - Keys 1 to 6 show the file's text or bytes instead. Key 7 shows the image, decoding any file whatever its extension.
- The hint row and the key bar show the items of the top view's help context: the viewer's while it is open.
- Editing, opening a document and running a program: see [process-launching.md](process-launching.md).

## Sixel images

- `detectTerminalGraphics` asks the terminal for its attributes and its cell size in pixels, before Turbo Vision takes
  over the input. Not on Windows, where Turbo Vision draws through the console.
- Turbo Vision does not know of the images. Below one, its cells are blank, in a text colour that nothing else has. The
  colour shows nowhere, but makes these cells unequal to all others:
  - `CTuiImageContent` finds them in `TScreen::screenBuffer` on every pass of the event loop. When some are missing,
    something covers the image, and it is drawn again once they are back.
  - Turbo Vision sends only the cells that changed. It leaves these alone when one image replaces another, so the new image
    goes over the old one with no blank between; it writes the cells around a smaller one, which erases the rest of the old.
- An image is drawn only after its cells have been there for a moment: Turbo Vision delays its output, which would erase it.
- Sixel has 256 colours, stated in percent. `sixelImage` chooses them for each image: large flat areas get their exact
  colours and no dithering, so that screenshots stay clean.
- Sending runs on the UI thread, as anything Turbo Vision wrote meanwhile would break the image. A 1240x700 photo is 0.8-2 MB.
- The cell size is read once. On a terminal where it follows the font size, images are off after that changes, until
  fcterm restarts.

## Settings and logging

- The terminal UI shares the GUI's settings, tabs included: see [persistence.md](persistence.md).
- View > Settings edits the GUI settings that apply in a terminal. Some others have terminal counterparts outside the
  settings: the colour theme (View > Theme), and environment variables for the editor and the shell
  ([process-launching.md](process-launching.md)).
- `--settings-dir <folder>` keeps the settings in an INI file under that folder; the tests use it.
- Qt's messages go to `file-commander-tui.log` in the temporary folder: stderr would draw over the screen.

## Terminal input

- Which keys arrive on which terminals, and how Turbo Vision reads them: the "Terminal input" section of
  [the module's README](../terminal-ui-support/README.md). Check a new shortcut against it.
- Ctrl+C acts as Esc in a modal view and in the filter line. Elsewhere it exits.
- The GUI's Ctrl+Shift+D is Alt+I here: Windows Terminal binds Ctrl+Shift+D itself.

## Build and packaging

- `app.pro` includes the module's `terminal-ui-support.pri` and `tests.pro` its `test-harness.pri`: the module's README
  has what each brings in.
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
- The `fcterm` command (Linux, macOS): `installTerminalCommand` in the core picks the link's target and words the outcome,
  for both front ends; cpputils' `system/commandlink.hpp` creates the link. From an AppImage the link leads to the AppImage
  file, and `AppRun` starts `fcterm` when it was run under that name. Windows has no such command yet:
  `fcterm.exe` shares its folder with the Qt DLLs, which must not go on PATH.
