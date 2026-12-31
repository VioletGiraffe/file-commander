# Qt GUI app (`qt-app/`)

The GUI is a Qt Widgets executable. `qt-app.pro` is its authoritative source list; Designer forms live beside their
owners. Filesystem and panel access goes through `CController`.

## Source map

| Area | Start here |
|------|------------|
| Startup and application settings | `src/main.cpp` |
| Commands, focus, shortcuts, ownership | `src/cmainwindow.{h,cpp,ui}` |
| Function key buttons (F3 to F8) | `src/functionkeybar/` |
| Panel tabs and visible-side state | `src/panel/cpanelwidget.{h,cpp,ui}` |
| File-list view/model/delegate | `src/panel/filelistwidget/` |
| Context menu of files, folders and volumes | `src/panel/filecontextmenu.{h,cpp}`: Explorer's on Windows; elsewhere the system's actions the app has no command for. Linux and FreeBSD reach the file manager and UDisks2 over D-Bus: `src/panel/freedesktopshell.{h,cpp}`. macOS: Finder, Share, Quick Look and Eject in `src/panel/macshell.{h,mm}` |
| Clipboard: files cut, copied and pasted; an image or text pasted as a new file | `src/panel/fileclipboard.{h,cpp}` |
| Quick view | `src/viewerwindow/cviewerpage.{h,cpp}`, `src/panel/cpaneldisplaycontroller.{h,cpp}` |
| Viewer windows (F3) | `src/viewerwindow/` |
| Editor windows (F4) | `TextEditorWindow` in the code-editor submodule |
| Blocking shell operations: native delete, clipboard paste, Eject | `file-operations/shelloperations/` |
| Command-line output panes | `src/commandoutput/`; see [process-launching.md](process-launching.md) |
| Programs menu editor | `src/programseditor/`; see [process-launching.md](process-launching.md) |
| Favorites | `src/favoritelocationseditor/`: the popup the star button and Ctrl+D open, and the editor. The list is the core's `CFavoriteLocations` |
| File-operation UI | `src/progressdialogs/` (launch, confirmation); the dialogs are in `file-operations/fileoperationsui/` |
| Search, tools, and settings | `src/filessearchdialog/`, `src/tools/`, `src/settings/` |
| File and volume icons, thumbnails | `src/iconprovider/`; the app's glyphs replace the OS's default folder icon and its unknown-type icon. `CThumbnailProvider` (the core's `src/pluginengine/`) serves the OS's thumbnails to file lists that show them and to plugins; on Linux and FreeBSD, those in the freedesktop.org cache, and what the installed thumbnailers make for the rest. The OS's icons and thumbnails are painted through qtutils' `CExactSizeIconEngine`: scaled once, from the original, to the size on screen |
| Themes | `src/themes/`; the app-independent parts are in `qtutils/theme/` |
| Desktop entry of the Linux AppImage | qtutils `appimage/appimagedesktopentry.h`, on the AppImage's own `installer/linux/file_commander.desktop`; `main()` sets its file ID |

## Main window

`main()` owns `CController`, `CPluginEngine`, `CIconProvider` and `CThumbnailProvider`; `CMainWindow` borrows them and owns the panel
widgets and their display controllers. Its current/other panel pointers follow focus rather than fixed left/right
position. It routes commands, converts UI state into core requests, owns the resulting dialogs, and materializes plugin
menus. A UI timer drains the controller, panel, icon provider and thumbnail provider execution queues.

When the core withdraws a list, `CPanelWidget` empties its model at once but stops painting briefly, so a listing that
arrives in time replaces the old frame with no blank frame. The whole panel stops: an ancestor paints the panel's glow
across its area.

After the application event loop and native shell operations finish, `main()` explicitly shuts down the controller
while the window and plugin modules remain alive. Stack declaration order then destroys the window, icon provider,
plugin engine, thumbnail provider, controller, shell runner, and application in that order. The main window destroys the viewer windows
still open, so no plugin-made widget outlives the engine.
During engine teardown, each plugin's proxy retires its tagged work before the plugin instance is destroyed; the
controller remains alive throughout that sequence.

## Themes

The app always runs one of its own themes on the Fusion style. qtutils' `CThemeController` stores the colour scheme and
one theme name per polarity and announces changes; `installTheme()` applies the selected theme's palette, font and
stylesheet. A theme's structure, rounded or flat, selects the stylesheet's sections. Its panel layout sets the panels'
row order and where a flat panel's frame runs: through the path row, or under the tabs, which stand on it. A flat panel
draws its own frame.
The application style is Fusion behind two qtutils proxies: `CTextCursorHidingStyle`, so that a `CLineEdit` can draw a block cursor, and
`CHeaderSortMarkStyle`, which keeps a sorted column's title clear of the sort mark.
The menu bar is a `CMenuBar`, which can colour the mnemonic letters.
`--widget-gallery` on the command line also opens qtutils' widget gallery, a window of every stock control, for
checking a theme's coverage.

The application palette is the only part of a theme that reaches a plugin. qtutils is linked statically into the app
and into every plugin, so `CThemeController::instance()` in a plugin is a separate object that the app's choices never
reach. Plugin code reads its widget's palette. App code reads `appliedTheme()` for what neither the palette nor the
stylesheet carries: layout geometry, the file list's shape, a colour without a palette role such as error text.

Under the application stylesheet a `setFont()` lasts only until the widget's next repolish (qtutils'
`docs/qt-styling-quirks.md`). The file list views take their font through qtutils' `setFontThroughStyleSheet()`.
Tablet mode enlarges the application font, which the theme module owns.

Deferred styling work is in [styling-todo.md](styling-todo.md).

## Panel widget and file-list MVC

Each side stacks two views, shared by its tabs: `CFileDetailsView`, a `QTreeView` with a row per item, and
`CFileFlowView`, a `QListView` whose items flow in lines stretched to fill the width. The flow view has two arrangements:
thumbnail tiles in rows that scroll vertically, and the brief view's icons and names in columns that scroll horizontally.
The two are one layout on swapped axes, so they share the fitting, the key navigation and the position keeping.
The active tab's view mode picks the view on screen, and only that one holds a model: a view off screen would still
follow every change of it. Both derive from `CFileListViewBase`, which implements `IFileListView`, the interface the
panel and the interaction use.
Every tab owns a `PanelTab` with its model, selection model, view mode, a thumbnail size each for the details and the thumbnail view, and saved column layout;
the widget's unqualified model pointers alias the active tab's. The model holds the thumbnail size of the tab's view, and
activation sets the view's icon size from it. Painting only reads the thumbnail cache: an item shown without its
thumbnail requests it if the panel still shows the item 150 ms later, so the items a scroll passes request nothing.
The first paint of a list shown anew (another folder, a tab or view switch) requests its missing thumbnails at once.

The tab bar, UI vector, and core tab list remain position-aligned, but cross-layer calls use the stable ID stored in
tab data. Positions must be resolved again immediately before close or reorder operations.

The tab bar is a `CTabStrip`, not a `QTabBar`, whose tab layout is private and has one row: its tabs wrap into rows
at the panel's width and keep their order. The stylesheet styles them as push buttons.

The widget and the main window implement the core listener interfaces; which callbacks each handles and on which
thread they arrive is in [notifications.md](notifications.md).

The path row is a `CBreadcrumbBar`: a button per folder of the path, each with a menu of its subfolders, those leading
to visited folders first. Typing a path switches the bar to the path editor, a `CHistoryComboBox` holding both sides'
visited-locations logs.

Only the tab on screen is refilled from its controller panel: background-tab notifications are filtered by stable ID,
and a background tab's model keeps its last rows until activation refills it. Tab activation swaps the models and
the view state. The Qt-specific activation ordering belongs in `CPanelWidget::activateTab()`, not here. See
[tabs.md](tabs.md).

Within one navigation (`CPanel::navigationId()`), a refill updates the model row by row: the selection, the cursor, an
open rename editor and the rows on screen stay put. A contents notification that carries changes made in place applies
only those (`CFileListModel::applyChanges`). A navigation, even to the folder in view, resets the model, as does
a refill changing too many rows for an update to pay off; the widget then places the cursor.
A cursor item the core designates (a created or renamed entry) is usually not listed yet: the tab holds it as a target
until a refill lists it, a navigation starts, or the cursor is moved.

Each panel's `CFileListInteraction` owns the orthodox selection gestures and keyboard/mouse behavior, and the signals
and observers the panel and the main window listen to. The view passes its input events to it and supplies only what
depends on its layout, such as where a navigation key moves the cursor. The model is the Qt side of a core
`SortedFileList` (`file-commander-core/src/filelist/`), which holds a copy of the rows and sorts and filters them with the
tab's sorting and name filter. None of the interaction, the views and the model depends on the controller or the OS shell. The details view paints the row bands and lines, the column separators, the
selection and the cursor behind each row; its delegate paints the cells and defines the row geometry. An item of the
flow view is one cell: its delegates, one per arrangement, paint its selection and cursor too. Views and delegates take their colours from the widget
palette and the items' shape from a `FileListLook`, which the panel passes on from the theme.
Drag/drop uses the same operation launch boundary as commands.

The file search and Statistics windows each list their files in a `CFileListModel` of their own, dated to the second, in a
plain `QTreeView` (`showFileListInTreeView()`). The Statistics window's sizes have four significant digits.
A search window starts in arrival order, whatever sorting its saved header state holds. Its list stays on the newest rows
while scrolled to the bottom, unless the current row is on screen. A third click on a column title returns to arrival
order. A sorted list merges each batch in one pass. The end of a search moves the focus to the results unless the user
acted during it.

The duplicate files window polls a `CDuplicateFinder` and lists its sets in a `CDuplicateSetsModel`, which inserts each new set
where it sorts. As in a search window, a sorting lasts only as long as the window.

The selection belongs to the tab's `CPanel`, and the selection model shows a copy. Gestures push their changes into
the core from `selectionChanged`. After every refill and every change made through the core, the widget copies the
core's selection back: Qt changes a selection silently on a layout change or a reset, so the copy never relies on it.

## File-operation UI

The main window launches operations through the core's `fileoperationlaunch` (see [core-engine.md](core-engine.md)).
The dialogs it opens are described in `file-operations/doc/architecture.md`.

## Viewers

A viewer plugin supplies a `CFileViewer` widget; the app supplies the frame around it. `CViewerWindow` is the F3 frame.
`CViewerPage` shows a viewer as a page of a stacked widget and, while the files are of the same viewer plugin, loads
each one into the viewer already there. For quick view, each side's `CPanelDisplayController` has one over its panel; the
duplicate files window has one for its preview. `CMainWindow` tracks all these frames so `releaseFilesWithin()` reaches
every open viewer. See [plugins.md](plugins.md).

## Editor

The built-in editor is not a plugin: `CMainWindow` opens code-editor's `TextEditorWindow` and tracks it with the other tool windows.
- F4 opens it unless the Edit settings choose an external program; Shift+F4 always opens it. A file has one editor window.
- Closing the main window, which File → Exit does, first closes the editor windows and the visible file operation dialogs.
  Each asks first, about its unsaved changes or about cancelling its operation, and a refusal cancels the exit.
- `TextFileEditor` reads its file whole, but its watcher holds the file's folder open on Windows. That blocks moving or
  renaming any folder above it, not the folder itself. `releaseFilesWithin()` therefore stops the watch; the next save or
  reload starts it again.
