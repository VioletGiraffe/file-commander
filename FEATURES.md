# File Commander features

The full list of what File Commander can do, small and easy-to-miss features included.
Shortcuts are given for Windows and Linux; on macOS, use Cmd in place of Ctrl.

[Panels and navigation](#panels-and-navigation) | [Tabs](#tabs) | [File list](#file-list) | [Selection](#selection) |
[File operations](#file-operations) | [Clipboard and drag and drop](#clipboard-and-drag-and-drop) | [Viewers](#viewers) |
[Text editor](#text-editor) | [File search](#file-search) | [Folder and file tools](#folder-and-file-tools) |
[Batch rename](#batch-rename) | [Command line](#command-line) | [Programs menu](#programs-menu) |
[Favorite locations](#favorite-locations) | [Drives and volumes](#drives-and-volumes) | [Appearance](#appearance) |
[System integration](#system-integration) | [Settings and maintenance](#settings-and-maintenance) | [Terminal UI](#terminal-ui) |
[Not in other file managers](#not-in-other-file-managers)

## Panels and navigation

- **Back and forward** through the visited folders: Alt+Left / Alt+Right, Shift+mouse wheel over the list, or the mouse's
  back and forward buttons.
- **Backspace** goes to the parent folder and puts the cursor on the folder you came from.
- When you enter a folder again, the cursor is where you left it (Settings > Interface > "Respect last known cursor
  position").
- **Ctrl+/** or **Ctrl+\\** goes to the root of the current drive, and so does the button next to the path.
- **Ctrl+Home** jumps to the first file, skipping over the folders.
- **Typing** in the list jumps to the item whose name starts with the typed letters.
- **Ctrl+G** (Go to File Location) opens the folder of the item under the cursor, with the cursor on that item. Useful
  in search results and the flat "all files below" view.
- **Path bar**:
  - Click a folder in the path to go there; the cursor lands on the subfolder you came from.
  - Click the arrow after a folder for a menu of its subfolders, those leading to visited folders first.
  - Click the current folder or press Alt+D to type a path. The drop-down lists the folders visited in either panel.
  - A typed path can be relative to the current folder and can contain environment variables. On Windows, `E:` means
    the root of that drive and `/dir` starts at the root of the current drive.
  - Esc returns from the path editor to the list.
- The panels refresh automatically when the folder changes on disk. Ctrl+R refreshes manually, including the icons and thumbnails.
- **Thumbnail view** (Ctrl+F3, Cmd+Option+3 on macOS): the files and folders as tiles that fill the panel's width, each with its thumbnail
  and its name. Ctrl+F2 (Cmd+Option+2) returns to the details view. Each tab keeps its view.
- **Brief view** (Ctrl+F1, Cmd+Option+1 on macOS): the names with their icons in columns that fill the panel's width and scroll
  sideways.
- **Thumbnails**: the details and thumbnail views can show the thumbnails Explorer or Finder shows, 64 to 256 pixels in size; the details view
  shows icons unless you choose a size. On Linux, the ones the desktop's file manager has made, and the installed
  thumbnailers make the rest, sandboxed when bubblewrap is installed.
  Choose the size in View > Thumbnail Size, or hold Ctrl (Cmd on macOS) and turn the mouse wheel over the list. Each view
  of a tab keeps its own size.
  On Windows and Linux, the thumbnails made for File Commander are saved in the system's thumbnail cache; turn this off in Settings > Interface.
- The window title shows the folder names of both panels.

## Tabs

- **Ctrl+T** opens a new tab, Ctrl+W or a middle-click on a tab closes it, Ctrl+Shift+T reopens the last closed tab.
- **Ctrl+Tab** / **Ctrl+Shift+Tab** cycle through the tabs; Ctrl+1 to Ctrl+9 switch to a tab by its position.
- **Ctrl+Up** opens the folder under the cursor in a new tab. A middle-click on a folder opens it in a background tab.
- **Ctrl+Shift+D** opens the current folder in a new tab in the other panel, with the same view and sorting, and switches
  to it.
- Right-click a tab for Duplicate Tab (opens in the background), Duplicate Tab on the Other Side, Copy Path to
  Clipboard, Close Tab and Close All Other Tabs.
- A tab's tooltip shows its folder, the number of folders and files in it and their total size.
- Drag the tabs to reorder them. The tab bar wraps into rows instead of scrolling.
- Each tab has its own view, sorting, column layout and name filter. All tabs are restored on the next start.

## File list

- **Sorting**: click a column title, click again to reverse the order. The View menu has the same commands, in both views:
  Alt+Shift+F3 name, Alt+Shift+F4 extension, Alt+Shift+F5 date, Alt+Shift+F6 size (Option+F3 to Option+F6 on macOS).
  Names sort naturally (`file2` before `file10`).
  Sorting by extension keeps the folders sorted by name.
- Drag the column titles to resize and reorder the columns.
- **Name filter** (Ctrl+F): type in the box at the bottom of the list to hide the names that don't match.
  - `*` and `?` are wildcards, `;` separates alternatives. The text matches anywhere in the name; a leading `^` or a
    trailing `$` ties it to the start or the end of the name.
  - Enter returns to the list and keeps the filter, Esc clears it.
  - Items that the filter hides are deselected.
- **Hidden files**: Ctrl+Alt+H on Windows, Alt+H on Linux and macOS.
- **Folder sizes**: Space calculates the size of the folder under the cursor (and toggles its selection), Ctrl+Shift+L
  does it for every folder in the list.
- **Ctrl+B** shows every file in the folder and below as one flat list, with progress while it collects them. Folder
  links are followed.
- On Windows, hovering over an item shows its Explorer tooltip (file type, size, details such as image dimensions).
- The status line shows the count and size of the selected items and of all files and folders.

## Selection

- **Insert** toggles the selection of the item under the cursor and moves down. Space does the same, and also
  calculates a folder's size.
- **Shift+arrows**, **Shift+PgUp/PgDn** and **Shift+Home/End** select a range.
- **\*** inverts the selection.
- **Num +** / **Num -** select / deselect by pattern: `*` and `?` wildcards, `;` between patterns, and a "Files only"
  option.
- **Alt+Num +** selects every file with the same extension as the file under the cursor.
- Ctrl+click when nothing is selected selects both the item under the cursor and the clicked one.
- A plain click moves the cursor without selecting anything.
- **Ctrl+Shift+X** copies the paths of the selected items to the clipboard, quoted where needed.
- Items are deselected once they have been copied successfully.

## File operations

- Copy (F5), Move (F6) and every other command that takes items work on the selection, or on the item under the cursor
  when nothing is selected.
- **Destination field**:
  - For a single file it holds the full destination path, so typing a new name copies and renames in one step.
  - A trailing separator means "into this folder". A relative destination is resolved against the other panel's
    folder, and environment variables are expanded.
  - Links are copied as links unless you tick "Copy what links point to, instead of the links".
  - The prompt can be turned off in Settings > Operations. F5 and F6 then start right away, and Shift+F5 / Shift+F6
    still ask.
- **Conflicts are collected before anything is written**, and one dialog lists every collision in the whole operation.
  - The summary counts the destination files that are older, newer, the same, or of a different size.
  - One-click answers: Replace all, Replace older, Replace different (compares the contents when the sizes match),
    Skip all, and Merge for folders.
  - "Show list" lets you answer each conflict separately, or select several and answer them together. The Select menu
    picks all rows of one kind, for example every file whose destination is older. Right-click a row to open the
    source or the destination in the system file manager, or to copy its path.
- **Questions during the operation** offer Replace, Replace if different, Rename (it becomes the default button once
  you type a new name), Merge, Retry, Skip, "Make writable" for read-only items, and "Apply to all remaining".
- **Progress window**: appears only when the operation takes longer than half a second.
  - Speed, time remaining, and progress bars for the current file and for the whole operation.
  - Pause and Resume. Cancel pauses the operation while it asks for confirmation.
  - "Background" shrinks the window and frees up the main window. Several operations can run at once, and their
    background windows tile along the top of the screen.
  - Closes automatically if nothing failed, otherwise shows a summary with the errors.
  - On Windows the taskbar button shows the progress.
- **Delete**: F8 or Delete moves items to the trash (also Ctrl+Backspace on macOS). Shift+F8, Shift+Delete or a
  Shift+click on the F8 button deletes permanently.
  - On Linux and macOS, items that the trash refuses can be deleted permanently from the same dialog.
  - Right-click the F8 button for the Recycle Bin's menu on Windows, or for Empty Trash on Linux.
- While Shift is held, the function key buttons show their Shift variants, and Shift+click runs them.
- **New folder (F7)** and **New file (Shift+F7)** are prefilled with the name of the item under the cursor. `a/b/c`
  creates the whole chain of folders.
- **Rename in place**: press F2, or click the item under the cursor again. Only the name is selected, without the
  extension. Tab / Shift+Tab move on to renaming the next / previous item.
- An item inside a selected folder is not processed twice. Files being moved or deleted are closed in the viewers
  first.

## Clipboard and drag and drop

- **Ctrl+C**, **Ctrl+X**, **Ctrl+V** copy, cut and paste files, and are compatible with the system file manager.
- **Pasting an image** (a screenshot, for example) saves it as a PNG in the current folder: `clipboard.png`,
  `clipboard_1.png` and so on. Ctrl+Shift+V saves it as a JPEG instead.
- Drag files between the panels, or to and from other applications. A drop asks for confirmation like F5/F6.

## Viewers

- **F3** opens the viewer that suits the file. Shift+F3 (or a Shift+click on the F3 button) always opens the text
  viewer.
- **Quick View (Ctrl+Shift+Q, Cmd+Option+Q on macOS)** shows the file or folder under the cursor in the other panel and
  follows the cursor. Click inside it to use the viewer's keyboard shortcuts.
- **Viewer window**:
  - Ctrl+O opens another file in the same window (not in a folder's window), F5 reloads, Esc closes.
  - Each kind of viewer remembers its window size and position. Several windows open cascaded.
  - Right-click for the viewer's menus.
- **Text viewer**:
  - Keys 1 to 8 switch the view: 1 detect the encoding again, 2 Latin-1, 3 system code page, 4 UTF-8, 5 UTF-16, 6 hex,
    7 rendered HTML, 8 rendered Markdown.
  - Shift+W toggles line wrapping. Shift+S shows spaces and tabs as faint marks, except in the fast viewer and rendered
    HTML and Markdown. Both settings are remembered.
  - The encoding and the language are detected automatically. The status bar shows the result.
  - Syntax highlighting for about 400 languages, chosen by file name, type or first line (`#!` lines, `<?xml`, ...).
  - `.html` and `.md` files open rendered.
  - Large and binary files of any size open in a fast viewer without highlighting.
    Files over 25 MB are not loaded: they are read from disk as you view or search them, so they open at once and take little memory.
    Keys 1 to 6 keep your place in them. Line numbers past the first 25 MB appear as they are counted in the background.
  - Hex view: the number of bytes per line follows the window width, and bytes are coloured by class (NUL,
    whitespace, printable, control, non-ASCII). Right-click to copy the selection as hex or as text.
  - The fast viewer and the hex view copy up to 64 MB at a time.
- **Find** in the text viewer and the editor (Ctrl+F, then F3 / Shift+F3 for next / previous):
  - Options: Match case (Alt+C), Whole words (Alt+W), Regex (Alt+G), Highlight all (Alt+H).
  - Enter searches forward, Shift+Enter backward. A counter shows "match n of total", counting every match in the
    file; a long search or count shows its progress over the text, and Esc stops it.
  - Matches are highlighted in the text, the current one more strongly, and marked on the scroll bar. Click a mark to go to its match.
  - "Show list" (Alt+L) lists every match with its context, once the count is done. Type a number to jump to that match.
  - The options and the search history are remembered.
- **Image viewer**:
  - Ctrl+wheel zooms around the mouse pointer, dragging pans. Ctrl+0 fits the image to the window, Ctrl+1 shows it 1:1.
  - At high zoom the pixels are shown sharp, without smoothing.
  - A navigator thumbnail in the corner shows the visible area; click or drag on it to move there.
  - Animated GIF and WebP: Space pauses, Left / Right step through the frames.
  - I toggles the info strip (format, size, zoom).
  - Alt+Enter opens Image Info: format, channels and bit depth as the file stores them, colour space, compression ratio, EXIF orientation,
    a TIFF's page count; for JPEGs the coding process (baseline, progressive, ...), standard or optimized Huffman tables, chroma subsampling and
    restart markers; for animations the frame count, duration and a chart of the frame delays. For JPEG, TIFF, PNG and WebP files with EXIF: camera, lens, exposure, capture time and
    GPS location on a Photo tab, and every EXIF tag on an EXIF tab.
  - Save As (Ctrl+Shift+S) converts to PNG, JPEG, TIFF or WebP.
  - Ctrl+C copies the image. "Copy to Clipboard as Displayed" copies the visible part at its displayed size.
  - EXIF orientation is applied. The window sizes itself to the image, and its icon becomes a thumbnail of the image.
- **CSV viewer** (`.csv`, `.tsv`):
  - The delimiter, the encoding and the header row are detected automatically. The delimiter can also be set manually.
  - Click a column title to sort: numbers sort numerically, empty cells go last. A third click restores the file
    order. The row numbers always show each row's line in the file.
  - Lines starting with `#` are treated as comments and listed in a side pane. F8 / Shift+F8 jump to the next /
    previous comment.
- **Folder viewer**: F3 and quick view on a folder show what it contains, and on `..` the current folder.
  - The number and size of its files, the newest and the oldest item, and how much space each type of file takes. Files
    in the subfolders are not included.
  - Thumbnails of up to 24 images and videos, picked evenly from the whole folder. A folder with neither shows one from
    each subfolder instead, and a music folder shows its cover art. Files that are only online are not downloaded for them.
  - The README, with its Markdown formatted, up to its first 64 KB. Its images are not shown, and only links to websites and
    mail addresses work.
  - The 20 largest files and subfolders, with bars that grow while the subfolders are being measured. On hard disks, external
    and network drives, and for a whole drive, this starts only when you click the "Calculate folder sizes" button.
  - Click a section's title to hide or show the section, for every folder. A hidden section takes no time to prepare.
- **System previews** (Windows, macOS): F3 and quick view show other files in the system's previewers, for example
  Office documents and PDF files: those of Explorer's preview pane on Windows, Quick Look on macOS. On Windows, which
  formats are covered depends on the programs installed.
  - Windows: a file without a previewer shows the thumbnail Explorer shows for it, if there is one: a video frame, the album art of a
    song, a camera raw photo. Ctrl+wheel zooms and dragging pans, and the zoom carries over between files, as in the image
    viewer. A viewer enlarged after loading gets a sharper thumbnail.

## Text editor

- **F4** opens the built-in editor, or the external program set in Settings > Edit. Shift+F4 (or a Shift+click on the
  F4 button) always opens the built-in editor.
- F4 on a file that is already open in an editor window brings that window to the front.
- Syntax highlighting as in the text viewer. Ctrl+G goes to a line (Ctrl+L on macOS and GNOME).
- The View menu has Wrap Lines and Show Whitespace; both are remembered.
- Enter keeps the indentation. Tab / Shift+Tab indent / unindent the selected lines. Spaces or tabs are chosen to
  match the file.
- **Encodings**: taken from the BOM, otherwise UTF-8. If the file is not valid UTF-8, the editor asks which encoding
  to open it with. The File menu has Save with Encoding and Reopen with Encoding.
- **Line endings** are preserved, and can be changed to LF, CRLF or CR from the File menu.
- **Changes on disk**: an unmodified file reloads automatically; with unsaved changes the editor offers Reload or Keep
  My Changes. A deleted file is reported too.
- Saving is atomic: a failed save leaves the original file intact.
- Ctrl+Q closes the editor window; it quits the application only from the main window, and not on Windows. Exiting the
  application asks about every editor with unsaved changes.
- The editor window remembers its size and position.

## File search

**Ctrl+Shift+F** opens a search window. Several can be open at once.

- **Search for** a name: `*` and `?` wildcards, `;` between alternatives, `^` / `$` anchors. "Partial match" finds the
  text anywhere in the name.
- Search for files, folders, or both.
- **With contents**: plain text or a regular expression, with whole-word and case options.
- **Search in** is prefilled with the selected items, or with the current folder. Several folders can be given,
  separated by `;`. Relative paths, environment variables and `~` (Linux, macOS) work.
- **Exclude folders** by name, with wildcards: for example `.git;node_modules;build*`.
- Results appear as they are found. Enter or a double-click shows the result in the panel.
- Folder links are followed. A result found through a link is shown in italics, and its tooltip says so.
- **Send to panel** puts the results into the panel as one list, where you can copy, delete, rename them and so on.
- **Save results** and **Load results** keep a result list in a file for later.
- Right-click a result or press Ctrl+Shift+X to copy its path.
- Each field remembers its history; browse it with Up / Down or the mouse wheel.
- When the search ends, it reports its speed and the number of files that could not be read.

## Folder and file tools

- **Occupied space (Ctrl+L)**: the number of files and folders and the total size of the selection, along with its
  largest files. Enter on a file shows it in the panel. Several of these windows can be open.
- **Compare Folders by Contents** (Commands menu) compares the folders of the left and right panels recursively, byte
  by byte. The list shows what exists on one side only, what differs, and what could not be read. Enter shows the item
  in the panel that has it.
- **Find Duplicate Files** (Commands menu) finds files with identical contents, whatever their names and folders:
  - Limit the search by file name (for example `*.jpg;*.png`), to several folders, and by excluded folders, as in the file search.
  - Sets of identical files appear as they are found, those that free the most space first. The copies of the current set and
    a preview of the file (images and CSV tables up to 100 MB) are shown next to them. Enter on a file shows it in the panel.
  - "Send to panel" puts the files found so far into the panel as one list.
  - Mark copies one by one, or in all sets at once: all but the newest, all but the oldest, or the copies in a folder. One copy of
    each file always stays unmarked.
  - "Delete marked" moves the marked copies to the trash. Files that have changed since the search are skipped, and files that the
    trash cannot take, as on a network drive, stay.
  - Empty files, links and online-only cloud files are skipped.
- **Compare Files by Contents** (Commands menu) compares the file under the cursor with the file under the cursor in
  the other panel, or with the file of the same name in the other panel's folder. On Windows it also compares
  alternate data streams.

## Batch rename

**Ctrl+M** renames the selected items by rules, with a live preview.

- **Masks** for the name and the extension: `[N]` name, `[N2-5]` characters 2 to 5 of the name, `[N2-]` from the
  2nd character on, `[E]` extension, `[P]` parent folder name, `[C]` counter, `[Y] [M] [D] [h] [m] [s]` modification
  date and time.
- **Find and replace**, optionally with a regular expression and `\1` captures.
- **Letter case**: lowercase, UPPERCASE or Title Case.
- **Counter**: start, step and number of digits.
- The preview marks the names that would collide or are invalid, and Rename stays disabled until there are none.
  Renaming `a` to `b` and `b` to `c` in one go works.
- **Undo** reverts the last rename.
- Each field remembers its history.

## Command line

- Commands run in the current folder and show their output in a pane below the panels. Several commands can run at
  once, each in its own pane.
  - A pane appears only if the command prints something or runs longer than a quarter of a second.
  - The pane shows the exit code and the run time. Stop ends the command and every program it started.
  - After a successful command the pane closes in 10 seconds. Hovering pauses the countdown; pinning the pane or
    selecting text keeps it open. Failed commands stay open.
  - On Windows, a GUI program typed there starts directly, without a pane.
- **Ctrl+Enter** adds the name of the item under the cursor to the command line, Ctrl+Shift+Enter adds its full path.
- **Ctrl+E** recalls the previous command. Esc clears the line and returns to the panel.
- **Shift+F2** opens a terminal in the current folder, Alt+Shift+F2 opens one as administrator. The terminal program
  can be chosen in Settings > Other.

## Programs menu

Your own commands, which get the current state of the panels as arguments. Set them up in Programs > Configure.

- Placeholders: `{file}` the item under the cursor, `{name}` its name, `{sel}` the selected items, `{dir}` the current
  folder, `{other}` the other panel's folder, `{otherfile}` the item under the cursor in the other panel. Paths are
  quoted automatically.
- **Ctrl+Shift+F1** to **Ctrl+Shift+F12** run the first twelve programs.
- Drop executables onto the Programs dialog to add them.
- A preview shows the resulting command line for the current panels.
- Options: the working folder (current panel, other panel, or a custom folder); edit the command line before running;
  run in a terminal and keep it open afterwards.

## Favorite locations

- **Ctrl+D**, the star button, or a double-click on the free-space label opens the favorites.
  - Type to filter by name or path.
  - Shift+Enter or Shift+click opens the location in the other panel.
  - "Add Current Folder" is at the top. The entry of the current folder is shown in bold.
- **Manage** organises the favorites into nested groups with separators. Drag to reorder, or move items with Alt+arrow
  keys. Locations whose folder no longer exists are greyed out.
- Paths can contain environment variables.

## Drives and volumes

- Each panel has a button for every drive. Hover over one for its type, label and free space; right-click it for the
  system's menu, with Eject on Linux and macOS.
- Switching to a drive returns to the folder last visited on it, or to the other panel's folder if that one is on the
  same drive.
- On Windows, when a drive is removed, the panels that were showing it move to an accessible folder.

## Appearance

- **Themes**: six light and six dark. You choose one of each, and the system's colour scheme decides which one is
  used, unless you fix it to light or dark. Themes differ in layout and shape, not only in colours. The Settings
  dialog previews a theme live, and Cancel restores the previous one.
- The font of the file list can be chosen. The lines between the columns can be turned off.
- **Full screen** (F11). **Tablet Mode** (View menu) goes full screen with a larger font.
- Right-click the divider between the panels to make them equal in width.

## System integration

- **Context menus**: Explorer's own menu on Windows. On Linux and macOS: Open With, Show in the file manager or Finder,
  Properties or Get Info, Quick Look and Share on macOS, and Eject for drives.
- Enter on a file opens it with its default application, or runs it if it is a program.
- Overlay icons that other programs add to files and folders can be shown (Settings > Interface).
- On Windows, file icons update when another program changes them.
- Linux AppImage: Help > Install Desktop Entry adds File Commander to the applications menu.

## Settings and maintenance

- **Check for Updates** shows the changelog of every newer release, and on Windows installs the update from there.
  Updates are also checked automatically, at most once a day.
- **Report a Bug** opens the issue tracker and shows the application log to attach.
- The About window lists the active plugins.
- **Plugins** add viewers may and commands: see [doc/plugins.md](doc/plugins.md).

## Terminal UI

`fcterm` is the same file manager in a terminal. It shares its settings with the GUI, tabs and favorites included.
Most of the features above work there too; this section covers only what is specific to it.

- **Starting it**:
  - `fcterm [folder]` opens the folder in the left panel.
  - On Linux and macOS, Help > Install 'fcterm' Command (Tools in the terminal UI) makes `fcterm` available in every
    terminal, as a link in `~/.local/bin` or `/usr/local/bin`.
  - On Linux and macOS, `--tui` makes File Commander start the terminal UI instead. It also switches automatically on
    Linux without a display and on macOS over SSH.
  - `--settings-dir <folder>` keeps the settings in an INI file in that folder.
- **Keys that differ from the GUI**: Batch rename Shift+F2, Find files Alt+F7, Quick view Ctrl+Q, Open shell Ctrl+O,
  Copy paths Alt+C, Duplicate tab on the other side Alt+I, tabs Alt+1 to Alt+9 and Ctrl+PgUp / Ctrl+PgDn, Select by
  extension `=`, Select / Deselect by pattern `+` / `-`, Volumes Alt+F1 / Alt+F2.
- **Sorting** from the keyboard: Ctrl+F3 name, Ctrl+F4 extension, Ctrl+F5 date, Ctrl+F6 size.
- **Folder history** (Alt+F12) lists the visited folders, so you can go back to any of them.
- **View > Settings** holds the GUI settings that apply in a terminal: the copy/move confirmation, the lines between
  columns, and the cursor position in a folder entered again.
- **Mouse**: click and double-click in the lists, sort by clicking a column title, the wheel, the tabs and the key bar.
- **F4** runs the editor from `$VISUAL` or `$EDITOR`, else nano or vi (Microsoft Edit on Windows). Ctrl+O suspends the
  UI and opens a shell in the current folder.
- **Viewer**: text in several encodings, or hex. Keys 1 to 6 switch the encoding, Shift+W wraps (remembered, as in the GUI viewer), Ctrl+F finds.
- **Over SSH**, copying paths reaches the local computer's clipboard (OSC 52).
- **25 colour themes**, light and dark, many in true colour (View > Theme). Moving through the list previews each theme
  on the whole screen.

## Not in other file managers

Features that Total Commander, Far Manager, Double Commander and Midnight Commander do not have as installed, without
plugins (checked in December 2026).

- **A native GUI and a terminal UI** in one application, sharing the settings, tabs and favorites.
- **Copy and move conflicts are found before anything is written** and shown together in one dialog. The others ask
  at each conflict as they reach it.
- **"Replace different"** compares the contents of the two files. The others decide by date or size.
- **Several commands running at once, each with its output in its own pane** inside the window. The others have a
  single console or terminal, or open a separate window.
- **Pasting an image from the clipboard** saves it as a file.
- **CSV and TSV files** open as a table with sortable columns.
- **Markdown files** open rendered in the viewer.
- **Find in the text viewer** can list every match with its context.
- **Occupied space** lists the largest files of the selection, not only the totals.

### Also not in Total Commander

Besides the list above, Total Commander without plugins does not have:

- **A built-in text editor**: its F4 opens an external program, Notepad by default.
- **Linux and macOS versions.**
- **Syntax highlighting** in the text viewer.
- **Image viewer**: stepping through the frames of an animation, navigator when zoomed in, saving the image in another format.
- **Themes**: it has a dark mode and custom colours only.
