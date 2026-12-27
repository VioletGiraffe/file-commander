# Notifications and the navigation path

Core state changes reach the UI and plugins through listener interfaces, not Qt signals. Every panel listener is
attached to every tab of a side and receives the tab id; a screen-facing implementation filters against the active
tab id (see [tabs.md](tabs.md)). "Deferred" below means the callback is queued and runs on the main thread during a
queue drain; [threading.md](threading.md) lists the queues and who drains them.

## Listener map

| Interface (declared in) | Fires when | Delivery | Implemented by |
|-------------------------|------------|----------|----------------|
| `PanelContentsChangedListener` (`cpanel.h`) | a tab's list is committed or items in it change in place (`onPanelContentsChanged`), or it is withdrawn (`onPanelContentsInvalidated`) | deferred via the tab's UI queue; both share one queue tag, so a commit within the same drain replaces the withdrawal. The `PanelContentsChange` and the cause are taken when the notification runs: one coalesced notification carries every change committed before it, and a listing among them makes it a full refill. The first notification after a navigation's listing reports the navigation's cause; the others report `refreshCauseOther` | `CPanelWidget` (refills the model), `CMainWindow` (path bar, title), `CTuiPanel` (refills its list, title and status line), `CController` (persists tab state) |
| `CurrentItemChangedListener` (`cpanel.h`) | the core designates a tab's cursor item | deferred via the tab's UI queue | `CPanelWidget` |
| `CurrentPathChangedListener` (`cpanel.h`) | a tab's directory changes; not on refresh | synchronous, inside `CPanel::setPath` on the caller's thread | `CController` (visited-locations log) |
| `CController::IVolumeListObserver` (`ccontroller.h`) | a volume changes, flagged significant for the list, readiness or a label; a side's current volume changes | volume list: deferred via the enumerator's own queue and timer; current volume: synchronous from the controller's navigation call | `CPanelWidget` |
| `IconsChangedListener` (`file-commander-core/src/pluginengine/iconschangedlistener.h`) | some icons changed: a precise icon arrived, or a cached one was marked stale (`onIconsChanged`); every icon is invalidated (`onAllIconsChanged`) | arrivals: deferred via the icon provider's queue; the rest: synchronous, on the main thread from the caller | `CPanelWidget` |
| `CController::subscribeToPanelContents` | the active tab's list is committed | from the controller's own `onPanelContentsChanged`, so main thread, under the panel's list mutex; see [plugins.md](plugins.md) | plugin proxies |

A front end's `fillFromPanel` also runs without a notification (a tab closed, the filter, sorting), so a refill does not
mean a listing arrived. Display tied to a listing still being collected, such as the flattened listing's file count,
ends only on a fill from a committed listing.

## Navigation path

What one `CController::setPath` does, with the thread boundaries marked. Watcher-triggered refreshes and tab
activation take a fresh snapshot and continue from step 3.

1. Main thread, `CController::setPath`: calls `CPanel::setPath`, then records the directory for the side's current
   volume and fires `currentVolumeChanged`.
2. Main thread, `CPanel::setPath`: an active tab resolves the nearest accessible directory (the requested path's
   ancestors, then the previous path, then history, then home), skipping candidates under a folder already found
   unlistable. An inactive tab takes the requested path as given, without reading the disk. Then, under the list
   mutex, it updates back/forward history, fires `CurrentPathChangedListener`, arms the watcher if the tab is active,
   records the cursor for the folder being left or entered, and takes the generation/path/mode snapshot. The previous
   list is withdrawn here (`onPanelContentsInvalidated` is queued). An inactive tab stops at this step.
3. Panel listing pool: enumerates the directory into worker-local storage. A directory that cannot be listed makes the
   worker resolve another one as in step 2, and the main thread then moves the panel there, from the mutex part of
   step 2 on.
4. Worker, `publishFileListIfCurrent`: commits under the list mutex only if generation, path, and mode still match,
   then queues `onPanelContentsChanged`. A list that replaces a withdrawn one also calls the wake-up callback given to
   `CController`, so the front end drains its queues without waiting for its timer or event timeout.
5. Main thread, queue drain (`CController::uiThreadTimerTick`, called by `CMainWindow`'s timer or `CTuiApplication::getEvent`):
   the listeners run. In the GUI, `CPanelWidget` refills the active tab's model from the panel and copies the tab's selection
   into the view, and `CMainWindow` updates the path bar and title. In the terminal UI, `CTuiPanel` refills its list, title and
   status line. `CController` saves tab state, and plugin subscribers receive the committed list.

The rules behind steps 2 and 4 are in [core-engine.md](core-engine.md), "File-list publication".
