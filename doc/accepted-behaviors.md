# Accepted behaviors

Edge behaviors and gaps that were reviewed and accepted. Reviews do not report them again unless a code change
invalidates the reason given.

## Filesystem watchers

- A filesystem driver or file server that accepts a change watch but never delivers notifications leaves its folders
  without automatic refresh: no API reveals it, and the defect is the driver's or the server's. Handling is added only
  for one met in practice.
  - Windows network shares are therefore not polled: their servers report every client's changes, and polling would
    list the folder over the network every 2 s.
- On macOS a new watch can report a change made shortly before it started, refreshing the panel once more: FSEvents
  delivers such a change after the stream starts, and no API waits for it. Panel tests wait for their trees' changes to
  be reported before a panel watches anything (`waitUntilChangesAreReported()` in `paneltesthelpers.h`).
- A folder renamed away and replaced under its name keeps the watch on the old folder when the watch cannot follow the
  folder's own name (Windows: an unreadable parent; Linux: an unreadable ancestor moved). Coverage is partial there, so
  the poller follows the path: the panel stays correct, with polling latency, until it leaves the folder.
- A watched folder that left its path is watched again once it is back (`CFileSystemWatcher::rewatchIfFolderIsBack()`).
  If its notifications then fail to set up, they are retried at every check, with no polling meanwhile: the folder has
  no automatic refresh until a retry succeeds or the panel enters it again.
- Navigating to a polled folder lists it twice, for the poller's baseline (`captureBaselineState()`) and for the
  panel: sharing one listing needs a new thin_io API and a second way to set the baseline, and a polled folder is
  listed every 2 s anyway.
- A tab keeps its parked `CDirectorySnapshotPoller` thread from its first poll until the tab closes, and a polled
  flattened view has one more while shown: only folders without dependable notifications are polled, so few tabs ever
  start one.
- A folder link's target that moves while a flattened view follows the link goes unnoticed on Windows, and on Linux
  when it moves with one of its ancestors: the view keeps showing the moved folder's changes under the dangling link
  until it is listed again. Noticing it would take a watch on each target's parent on Windows and on its ancestors on
  Linux. macOS reports it.
- On a case-insensitive Linux volume (FAT, exFAT, a casefold folder), a rename that changes only a name's case leaves
  the old spelling next to the new one in a flattened view until the view is listed again: Linux has no call that reads a name's stored
  spelling (see `get_directory_entry`), and listing the parent folder instead would list a FAT folder for every object
  built from a path.
- A refresh started while a flattened view's first listing is still arming the watch replaces that listing. A change made
  after the refresh's scan has passed it, and before the watch exists, shows at the next change or refresh.
- An exception while the listing pool reads a flattened view's watch (out of memory) leaves the view unwatched until it
  is entered or the tab activated again.
- A read of a flattened view's watch that waits for a listing pool worker holds the watch's folder handles after the view
  is left, until a worker is free.
- On macOS a read of a flattened view's watch looks up the path of every pending event before it walks, and leaving the
  view does not cut that short (`interpret()` in thin_io's `directory_watcher_fsevents.cpp`).
- On Windows, a folder link replaced in place while a walk is cut short by the eject of another link's volume keeps its
  watch on the old target. Coverage is partial from then on.
- On Windows, lost events reported in the same read as the eject of a followed link's volume walk the tree again, and
  that walk can reach the link and touch the volume during its eject, which can make the eject fail.
- On Windows, running out of memory while a watch follows a folder link can leave a pending read writing into freed
  memory, or end the app (`unfollowLinks()` is `noexcept` and allocates): out of memory, any part of the app can fail.
- On Windows, a followed link's eject notification can be registered on a handle value that another open reused after an
  eject closed the link's handle (`registerLinkVolumeNotification()`). That other device's eject then also closes the
  links to the link's volume: they are watched again when the eject ends, and stay unwatched if that device is removed.
- On Windows, the watch and the poller open the folder again as soon as the volume's unlock is seen, which in a device's
  removal could come before the removal is done; nothing delays the open beyond the panel's next timer tick or the next
  poll. On a USB card reader, a device eject sends no unlock, and a media eject sends it once the media is out (the
  removable-drive probes in thin_io's tests); other drives are not measured.
- On Windows, a media eject can freeze the UI once, for up to about 1 s: the watch's reopen after the unlock runs in
  `read_events()` on the UI thread and waits for the empty volume to mount again. Measured on a USB card reader with the
  `[media_eject]` probe in thin_io's tests: 0.55 s and 1.0 s in 2 of 6 runs, under 50 ms in the others.
- On Windows, a lock of a watched volume from the thread that made the watch or reads its events is refused after
  60 s (thin_io `directory_watcher`). The app locks no volume itself, and Explorer's Eject command, which the app runs on
  the UI thread, returned in 2 ms (measured): its lock runs elsewhere.
- On Windows, the watched folder and its parent share one eject state (`onVolumeEvent()`), also where they lie on
  different volumes, such as a folder that is a mount point. An eject on either volume pauses the whole watch, which then
  resumes with an overflow: one extra listing. The removal of the parent's device stops the watch, but the folder's path
  runs through the parent and is gone too.
- On Windows, an event pass after a followed link's eject started can walk the tree again and open the link's target on
  the ejecting volume: the eject fails once if that open lands before the volume is locked, a few milliseconds after the
  eject starts. Only watches that follow links walk, in the app the flattened view.
- On Windows, an eject waits for a poll's listing in progress (`thin_io::volume_eject_guard`): a slow listing delays the
  eject by its duration. Windows waits up to 30 s for a notification handler (measured with the removable-drive probes);
  a listing longer than that makes the eject fail.
- On Windows, whether internal (non-removable) volumes deliver the eject notifications is not verified. Where they do
  not, the watch and the poller keep their handles through a lock or eject of such a volume, which then fails as in use.
- On Windows, a poller that starts while its volume's eject is under way lets its listings run during that eject:
  `thin_io::volume_eject_guard` starts open and misses the eject's start. The guard's own open of the folder, or a
  listing, makes the eject fail once if it lands in the milliseconds before the volume is locked.

## Content search

- A regex match longer than the 4 KiB margin around each scan window is not found where it crosses the window's edge
  (`fileContentsMatches`): a regex match has no bounded length, and a query that long is not a real use. One subject per
  file and PCRE2 partial matching were considered and declined.

## Search windows

- With several windows open, the last one to close wins:
  - A file search window saves its excluded folders on closing, edited or not, over a newer list that another window saved.
  - A field's history is saved as loaded when its window opened, plus the window's own entries. Entries that another window
    added since then are lost.

## Duplicate files

- Windows: a file too large for the Recycle Bin may still get the shell's question whether to delete it permanently, though the
  window only moves files to the trash (`OsShell::moveItemsToTrash`). Not tested: it takes changing the user's Recycle Bin settings.

## Folder comparison

- On Windows, a volume that reports named streams (`FILE_NAMED_STREAMS`) but rejects the stream listing as unsupported
  reads as holding none (thin_io `alternate_streams()`). An identical file with streams on the other side then compares
  as different (`compareAlternateStreams()`) and is replaced at every comparison: no such filesystem is known, and the
  comparison replaces whatever it cannot prove identical.
- The stream comparison has no test on an SMB share.
- "Replace only if different" reads a same-size cloud file whose contents are not on this machine (a OneDrive
  online-only file, an iCloud Drive dataless file) to compare it, which downloads it, when its modification time is
  within 2 s of the source's. Replacing it unread would upload it instead, and add a cloud version of an unchanged file.

## Tabs

- Closing a tab does not cancel its tasks cooperatively: not worth the complexity at this app's scale.
  - Closing a tab with a polled flattened view's watch still queued in the listing pool can destroy the watch under the
    queue's lock, which waits for a running poll and holds up other tabs' listings. The UI thread waits for that poll
    wherever the watch is destroyed at the close.
- Every UI tab creates its models up front (`CPanelWidget::PanelTab`); creating them on first display was declined.
- A tab remembers the cursor position in every folder it visits until it closes (`CPanel::_currentItemHashForFolder`):
  one path and hash per folder, and a tab rarely visits thousands of distinct folders.
- Only the active tab's history is saved, under one key per side, and the back/forward position is not saved: per-tab
  history persistence is not planned.
- After a tab switch, a plugin subscribed to panel contents keeps the previous tab's contents until the new tab's
  listing completes: no plugin subscribes, and publishing on the switch must happen outside `_pluginAccessMutex`.

## Panel background work

- A superseded listing, a flattened recursive scan included, runs to completion: with 4 listing threads, it delays
  other listings only when 4 of them run at once.
- A folder size calculation runs to completion after its panel leaves the folder: it runs in the statistics pool, so
  it cannot delay a listing.
- A folder size, in the Statistics command, a panel or the folder viewer, counts a folder twice when the scanned tree also
  holds a link to it. The scan remembers only the folders that links point to: remembering every folder would need each
  one's identity, and slow every scan.
- A size calculation that finishes after a newer one for the same folder, or after the panel left the folder and came
  back, publishes its older size: a calculated size is a snapshot anyway, and recalculating corrects it.

## Favorites

- On Linux, favorites under the home folder and elsewhere on its disk get two availability-check threads on that disk
  (`CFolderAvailabilityChecker`): the volume list shows the home folder as a volume of its own. Grouping the checks by
  device was not judged worth it.

## Windows shell integration

- A Cut does not outlive the app: the clipboard is flushed only for a Copy, because a flushed Cut makes a second paste
  fail.
- Search views, and flattened views their watch does not keep current, refresh after a context menu verb ran; a verb
  whose handler finishes asynchronously can complete after that refresh, and its changes show at the next one.
- The system preview viewer shows "The file was closed" after a delete or rename the user cancels: the app closes the
  viewed file before asking, and a preview handler releases its file only by unloading. The preview returns when the
  cursor moves or on F5.
- The system preview viewer cannot release its file during a preview handler's own call: a handler that runs a message
  loop inside a call lets a delete or rename start then, and that operation can find the file held. The file is
  released when the call returns. None of the handlers measured does this (Edge's PDF, RTF, MHTML, fonts).
- Exit waits for a system thumbnail extraction that is running, hundreds of ms for a video: Windows cannot cancel one,
  and the task runs the plugin's code, so the plugin's unload waits for it. The file list's thumbnails also wait, for at
  most one extraction per thumbnail pool worker. On Linux and FreeBSD, exit kills a running thumbnailer instead.
- A delete or rename right after a file is selected in the system preview can coincide with its thumbnail extraction.
  Measured: renames during extraction succeeded for MP4 and camera raw files; the photo provider appears to hold a raw
  file without delete sharing for a few ms while reading it, too short a window to hit in testing.
- The folder viewer keeps requesting thumbnails while files inside the viewed folder are deleted, moved or renamed, so an
  operation can find one of these files open. Unmeasured. An operation on the viewed folder itself stops the requests,
  but up to 4 thumbnails already requested are still made: they can't be cancelled, on Linux for up to 10 s each.
  The folder's README is the same: it is open while it is being read, 64 KB at most.
- The folder viewer's thumbnails share the file lists' thumbnail pool, so a folder of videos can delay those in a file list.
- While the folder viewer measures folder sizes, Windows can refuse to rename or move a folder inside the viewed one. An
  operation on the viewed folder itself waits for the listings in progress first: on a hung network share, as long as the share does.
- The folder viewer's folder sizes include the drives mounted or linked inside the viewed folder, as the Statistics command
  does, also when the scan starts on its own. An unreachable share there holds up the scan, and the app's exit.
- The folder viewer calculates folder sizes only at the press of a button on every USB drive, on ZFS and on FreeBSD, SSDs included:
  USB adapters can report a hard disk as an SSD, and the kind of disk is not detected on the other two.

## Text viewer

- In the hex view and in a file over 25 MB, a regex match reaches at most 64 KB past the 1 MB block it starts in: Find searches in
  blocks. A longer match is cut there or, if the regex needs its end, not found.
- A file over 25 MB stays open while it is viewed, as text and as hex: it is read as needed. On Windows, this is in the way of:
  - other programs that save the file by renaming a new one to its name, or that rename its folder. They can delete or rename the file;
  - the built-in editor, which saves that way too: saving fails until the viewer shows something else;
  - the app's own copying, moving and renaming over the file, only where the file system cannot replace an open file: FAT, exFAT, a network share.
    On NTFS they succeed, and the viewer shows the old content until the file is loaded again.
- A file over 25 MB shows "The file was closed" after a delete or rename the user cancels: the app closes the viewed file before asking.
  Press 1 to 6 in the viewer, or F5 in its window, to show the file again.
- The encoding of a file over 25 MB is detected from eight samples of 64 KB spread over it. What they miss is shown wrong until
  the user picks the encoding: a file whose only non-ASCII characters are elsewhere opens as UTF-8.
- Key 4 (UTF-8) shows any file over 25 MB, with a replacement character for each malformed byte. In a smaller file that is not UTF-8,
  the key does nothing: there the whole content is checked.
- Keys 7 and 8 (rendered HTML and Markdown) are disabled for a file over 25 MB: rendering needs the whole text.
- In a file over 25 MB, a line over 64 KB can continue on a new row at most once per 256 KB. Otherwise, showing one row could mean
  loading the whole file. Without line wrapping, a view of lines of tens of KB reads up to about 20 MB at once.
- After a jump to the end of a file over 25 MB, its lines are counted up to there in the background even if the user goes back:
  the line numbers are then there on return.
- Rendered HTML and Markdown open the images they name on any network share, on the UI thread: Qt treats such a path as a
  local file. A downloaded file can make Windows contact a server that way, and an unreachable one can block the UI.
  Images on the web are not loaded. Filtering the paths was not judged worth the code. The folder viewer's README loads no images.

## Linux thumbnails

- A thumbnailer in bubblewrap's sandbox can still connect to the user's Unix sockets: the session and system D-Bus, the
  Wayland socket, an ssh agent. A read-only bind does not stop `connect()`, and the inherited environment names the
  sockets. Over the session bus, a compromised thumbnailer could have the user's systemd run a command outside the
  sandbox. The sandbox stays as decided: the whole file system read-only.

## macOS system preview

- Space does not start a video in the Quick Look preview: a click gives the keyboard to Quick Look's view, not to the
  player inside it. The player's own button starts playback.

## macOS application

- An AppleScript `quit` fails with "User cancelled" (-128), and the app still quits: Qt answers the termination
  request with a cancel even when it accepts it, then exits from its own event loop. Every Qt app does this (measured
  with Qt 6.12). Scripts can treat -128 as success.

## Locking

- `CPanel::setPath` holds the panel mutex while arming the watcher, a blocking call: see [threading.md](threading.md).
- Path-change listeners run under the panel mutex: see `CurrentPathChangedListener`.
- `CVolumeEnumerator` notifies its observers while holding `_mutexForDrives`: see the member's comment.

## Tests

- `CLightningFastViewerWidget` (text viewer plugin): its wrap arithmetic has no test and is verified by inspection.
  Its search, and its columns without word wrap, are covered by `qtutils_test`.
- `CVolumeEnumerator`'s notification tags, which keep an insignificant change from replacing a pending significant one,
  have no test: a test needs a hook into its private notification path, which real device enumeration drives, to
  cover a two-value enum.
- `CFileSystemWatcher` has no test for a failing native watch, or for a folder switching from notifications to
  polling: either needs a hook that injects thin_io failures or forces the watcher's private fallback.
  `CDirectorySnapshotPoller` itself is tested.
