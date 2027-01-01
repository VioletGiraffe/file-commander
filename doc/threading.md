# Threading and concurrency

Qt's main thread owns the UI. Filesystem enumeration, operations, search, and polling run elsewhere and return
through execution queues, queued Qt invocations, listener callbacks, or typed operation events. Threading primitives live in the
`cpputils` submodule; read their headers before relying on exact queue or pool semantics.

## Execution map

| Owner | Mechanism | Work |
|-------|-----------|------|
| `CController` | shared listing pool, fixed size | `CPanel` file list updates and flattened views' watches and in-place updates, across sides and tabs, and nothing else |
| `CController` | shared statistics pool, 4 workers | `calculateStatsFor`: the Statistics command's scans and `CPanel` folder size calculations, and nothing else |
| `CController` | shared application worker pool, at least 8 workers | Plugin background work and moving to the trash |
| `CController` | UI execution queue | Plugin UI dispatch and work deferred past panel locks |
| each `CPanel` | UI execution queue | Panel result publication and observer delivery |
| each `CFileOperationJob` | interruptible thread | One copy, move, or delete request |
| `CShellOperationRunner` | interruptible thread per operation | Blocking native shell calls |
| `CFileSearchEngine` | interruptible thread plus bounded pool | Traversal and content matching |
| `CDuplicateFinder` | its own `CFileSearchEngine`, then one interruptible thread | Listing the files, then comparing them; the UI polls it |
| volume enumerator and snapshot poller | periodic threads | Device polling; directory polling where notifications may miss changes |
| `CIconProvider` | one COM apartment thread plus UI execution queue | Shell icon retrieval for the file list |
| the folder viewer plugin | own pool of 2 workers, created with its first viewer | `calculateStatsFor`: folder size scans of all its viewers, and nothing else |
| `CBackgroundTextSearch` (qtutils), for content that `CLightningFastViewerWidget` reads as it is shown: the text viewer's hex view and files too large to load | `CBackgroundTask` per step of 250 ms at most, one at a time | Find, the match count and the line count, reading the file in blocks. Each step ends by posting an event to the viewer: the find bar takes its result and starts the next one, and the line count goes on when there is no search to go on with. The viewer's own small reads, to show or copy bytes, are on the UI thread |
| `CThumbnailProvider` | own pool of 1-4 workers plus UI execution queue | The OS's thumbnails for file lists that show them and for plugins |
| `CFileSystemWatcher` | `thin_io::directory_watcher`, read on the UI tick; a tree watch is armed and read on the listing pool | Directory change notification; thin_io's own threads are in its README |
| `CFileComparator` | `CBackgroundTask` per comparison | One two-file content comparison; the UI polls it from a modal progress dialog |
| `CFolderComparison` | `CBackgroundTask` per comparison | Tree scan and compare; the UI polls it from a modal progress dialog |
| `CDuplicateDeletionCheck` | `CBackgroundTask` per check | Rechecking marked duplicates before they are deleted; the UI polls it from a modal progress dialog |
| `CBatchRenameRun` | `CBackgroundTask` per step | One batch rename step's renames, on the items the session hands out; the UI polls it from a modal progress dialog |
| `CFileStatisticsScan` | `CBackgroundTask` per scan | The Statistics command's scan; the GUI's Statistics window polls it, the TUI a modal progress dialog |
| `CFolderAvailabilityChecker` | one-thread pool per volume, abandoning running tasks at destruction | Whether folders exist, for the favorites editor, which polls it. A check of an unreachable network share can block for tens of seconds |
| the terminal UI's `CImageLoader` | one interruptible thread, one image at a time | Reading and scaling the images that the viewer and quick view show, which poll it. A new request replaces the view's last one |
| `calculateStatsFor` | the calling thread and the caller's pool (`parallelFor`) | Parallel directory statistics, complete on return |
| `CShellCommand` | `QProcess` owned by the UI thread | One command-line command; Qt reads its pipe and signals the owning thread |

`CMainWindow` drains every tab's panel queue, the icon and thumbnail providers' queues, and the controller UI queue on a timer.
`CTuiApplication::getEvent` drains the panel and controller queues before every Turbo Vision event. A listing that
replaces a withdrawn list wakes either front end to drain at once. Tagged queue entries can
replace older pending entries with the same tag; work queued during a drain waits for the next drain. The volume
enumerator drains its own notification queue on its own timer. Which listener each queue feeds is in
[notifications.md](notifications.md).

The folder viewer lists folders and reads their README files on the application pool. Its thumbnails come from
`CThumbnailProvider`, which it asks for at most 4 at a time per viewer: a request can't be withdrawn.
Its folder sizes are scanned on a pool of the plugin's own, because a scan holds its pool's workers until it ends. The UI polls
the scan's counters: the proxy is destroyed before the plugin, so a scan must not report through it. A cancelled scan ends
after the folders being listed. The plugin's destruction and the viewer's `closeFile()` wait for that, on the UI thread.

Both search front ends take their results from a `CFileSearchResultsBuffer` on the UI thread, on a timer: the search
threads only lock it to add theirs. Each front end aborts and joins its search before the buffer dies.
`calculateStatsFor` scans on whatever thread calls it, and on the statistics pool's workers: the caller is a
`CFileStatisticsScan` thread, or a statistics pool worker for a panel dir-size task, under the panel's abort flag.
A scan holds the pool's workers until it ends, so a long one delays the scans queued behind it, never other work.
A dir-size task waits for no other task: its own thread can complete the scan when every worker is busy.
A path bar folder's menu lists that folder on the UI thread as it opens: the folder is an ancestor of one just listed.
A file's context menu looks up Open With's applications and the files' types on the UI thread as it opens.
On macOS, `NSWorkspace` reports a failed Open With launch on a background queue, which hands it to the main queue.

## Panel lifetime and publication

Every pool task that captures a `CPanel` carries its nonzero task tag. Panel destruction aborts its scan and retires
the tag in both pools, removing queued work and waiting for already-started work from that panel without waiting for
other tabs. Controller declaration order keeps both pools alive until all panels are gone.

Every asynchronous list replacement captures generation, path, and display mode, builds locally, and commits
through `publishFileListIfCurrent()`. Invalidation only withdraws stale display data; committed notification is the
point where cursor, selection, persistence, and plugin state may change. Screen-facing callbacks filter by active
tab ID. See [core-engine.md](core-engine.md) for the complete publication boundary.

A flattened view applies the changed paths its watch reports in place, through one update task at a time on the
listing pool. The task rereads the paths outside the list mutex and commits under it:
- A listing that starts drops the changes handed over before it: it reads the disk after them. Those handed over later are
  rechecked after it commits.
- An update starts only while the view's listing is committed and no listing is pending.
- An update commits only if no listing began after it started: that listing may have read the disk after the update did.
- Changes read while an update runs wait for the next update.
- An update that finds a new folder link starts a listing instead of committing, from its pool thread.

A flattened view's watch has one owner at a time. The listing that enters the view arms it on the pool thread and hands
it to the UI thread through the panel's queue. A tick that finds it signalled moves it into a pool task, which reads it
and hands it back with the changes: a read can walk much of the tree. `CPanel::_abortTreeWatch` is set when the tab stops
watching the view. It ends a running walk and makes the watch stale: the watch is discarded with its changes, on the pool
thread if that finds it stale first.

## Lock and teardown boundaries

- `CPanel::_fileListAndCurrentDirMutex` protects directory/list state, the per-folder current-item map, and the
  tab's selection, name filter and sorting: a commit on a worker prunes the selection, and plugins read it from
  their threads. Panel
  worker tasks take their watcher baseline and enumerate the directory outside it; never widen a worker's critical
  section to cover either. `setPath` checks which folder to move to before taking it, and holds it while arming the
  watcher, a blocking call. A listing that finds its folder inaccessible searches for another folder on its worker,
  not on the UI thread.
- `CController::_pluginAccessMutex` protects active-tab structure, the active-panel state, and the
  panel/UI lifetime gate. Plugin-facing panel queries and UI enqueue hold it shared; tab/state mutations hold it
  exclusively.
  Shutdown holds it exclusively through panel teardown and establishes the empty-panel/unknown-active-panel
  postconditions before releasing it; later plugin calls derive their no-op result from the state they need.
- Panel-content subscribers run while the recursive panel mutex is held and may re-enter proxy queries on that
  thread. The controller gate must remain shared for queries: another plugin thread may already hold it while waiting
  for the panel mutex, so replacing it with `mutex` or `recursive_mutex` would create a cross-thread lock inversion.
  Do not invoke plugin callbacks while holding the controller gate exclusively.
- The snapshot poller's baseline and path generation are protected by its mutex across both poll-thread and
  panel-worker access.
- `CVolumeEnumerator` deliberately uses a recursive mutex because synchronous enumeration can re-enter getters.
- The icon retrieval thread enters an apartment once and idles in a COM-aware wait, never a condition variable: shell
  icon handlers are COM objects and the apartment must stay serviceable between queries. It produces `QImage`, never
  `QPixmap` or `QIcon`, which the UI thread builds on delivery. Requests carry a generation, so dropping the caches
  also retires whatever was already in flight.
- `CThumbnailProvider` keeps its own queue of requests: every pool task takes the newest one, so the rows on screen come
  first, and a request dropped from a full queue leaves a task that finds nothing. A request with a callback is never
  dropped: its caller waits for the answer. Pool tasks never touch `QPixmap` or `QIcon`; the UI thread builds them on delivery. Destruction empties the queue, sets the flag that kills the running
  thumbnailers (Linux, FreeBSD), and waits for the thumbnails being made.
- `CFileSearchEngine` retains a raw listener; its owner must wait for the search to finish before destruction.
- A `CDuplicateFinder`'s thread starts with the search and waits for it to end: the file list passes from one thread to the
  other at that join, without a lock. Cancelling sets the thread's flag before it stops the search, so the thread never
  takes a listing cut short for a complete one. Destruction joins on the UI thread, after the folder
  being listed, or the file being opened or read.
- `CShellOperationRunner` is owned outside the main window and drains UI events while waiting at shutdown. This
  preserves the native owner window and avoids deadlocking shell work that still marshals through the UI thread.
- Destroying a `CFileStatisticsScan`, `CFolderComparison`, `CFileComparator` or `CDuplicateDeletionCheck`, or cancelling a `CBatchRenameRun`, joins
  its thread on the UI thread: closing the Statistics window or cancelling a progress dialog waits until the work
  notices the cancellation. A statistics scan notices it between the paths it was given and between directory listings,
  a batch rename between items.
- Dropping a step of `CBackgroundTextSearch` joins its thread on the UI thread, after the block being read or searched, 1 MB at most: on Esc during a find,
  a new find, a match count that interrupts the line count, another file, closing the viewer, and `closeFile()` before the app deletes or renames the file.
  Esc during a match count leaves its step to end.
- A `CFileStatisticsScan` scans on the controller's statistics pool, so it must be destroyed before the controller.
  The GUI's Statistics window has no parent, so `~CMainWindow` deletes it with every other open tool window
  (`CMainWindow::trackToolWindow`), and `main()` destroys the main window first.
- A paused `CBatchRenameRun` waits on a condition variable before its next item. Cancelling and destruction set the
  cancellation flag before waking it, so it renames nothing more.

Structural lifetime constraints belong beside the relevant member declarations; preserve those comments when
changing declaration order.

Application shutdown is an explicit quiescence boundary. `main()` calls `CController::shutdown()` while the main
window and plugin modules are still alive. The controller takes the plugin-access gate exclusively, saves final
state, stops the volume enumerator, destroys the panels and retires their work, and establishes the empty state
before releasing the gate and discarding queued UI work. The shared application pool stops later in the controller
destructor, after plugin proxies have retired their tagged work, and the statistics pool with the controller's members.

## File-operation handshake

`CFileOperationJob`'s threading is described in `file-operations/doc/architecture.md`.

## Mandatory review after concurrency changes

Perform a separate invariant pass after reviewing the code and diff:

1. Name every shared field and the lock or thread that owns it.
2. Trace each flag and counter through success, cancellation, exception, and early return.
3. Pair every wait with a guaranteed state mutation and notification under the correct mutex.
4. Verify producers cannot outlive queues, callbacks, listeners, or captured owners.
5. Compare concurrent behavior and accounting with the serial equivalent.
6. For panel work, recheck task tagging, generation/path/mode validation, notification meaning, and tab-ID filtering.
