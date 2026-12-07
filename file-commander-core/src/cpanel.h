#pragma once

#include "cfilesystemobject.h"
#include "fileoperationresultcode.h"
#include "detail/file_list_hashmap.h"
#include "filelist/filelistsorter.h"
#include "filelist/filenamefilter.h"
#include "filelist/foldercontentssummary.h"
#include "filesystemwatcher/cfilesystemwatcher.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "hash/hash_functors.hpp"
#include "historylist/chistorylist.h"
#include "qtcore_helpers/qstring_hash.hpp"
#include "threading/cexecutionqueue.h"
#include "threading/cthreadpool.h"
#include "utility/callback_caller.hpp"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stddef.h>
#include <stdint.h>
#include <utility>
#include <vector>

class ListableFolderProbe;
struct FlattenedListingRecheck;

enum class Panel
{
	LeftPanel,
	RightPanel,
	UnknownPanel
};

enum FileListRefreshCause
{
	refreshCauseForwardNavigation,
	refreshCauseCdUp,
	refreshCauseOther
};

// What changed in a tab's committed listing since the previous contents notification
struct PanelContentsChange
{
	// Refill from CPanel::committedListing(): a listing was committed, or too many items changed to list. The other fields are then empty.
	bool full = true;
	// Changes committed in place, each read from the listing as it is now: applying one again changes nothing
	std::vector<CFileSystemObject> upserted; // Added and changed items
	std::vector<qulonglong> removedHashes;
};

// Callbacks name the tab they come from: a listener is attached to every tab of a side, so a listener that only
// deals with the one on screen (as opposed to, say, persisting all of them) must compare tabId against
// CController::activeTabId() rather than assume the notification is about the tab it's showing. Applies to
// CurrentItemChangedListener below as well.
struct PanelContentsChangedListener
{
	virtual ~PanelContentsChangedListener() = default;

	// A change that is not full describes the committed listing of the tab's current view.
	// operation: the navigation's cause in the first notification after a navigation's listing; refreshCauseOther in the others.
	virtual void onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause operation, const PanelContentsChange& change) = 0;
	// The tab has moved to a view whose listing isn't ready yet, so the contents it reports are empty until the
	// onPanelContentsChanged that follows. Handle display only: anything derived from the contents (current item,
	// selection, persisted state, data published to plugins) must wait for that notification.
	virtual void onPanelContentsInvalidated(Panel p, qulonglong tabId) = 0;
};

struct CurrentItemChangedListener {
	virtual ~CurrentItemChangedListener() = default;

	// Delivered asynchronously, so folder names the directory the item was recorded for: the tab may have
	// navigated elsewhere in the meantime, where that item isn't the current one.
	virtual void onCurrentItemChanged(Panel p, qulonglong tabId, const QString& folder, qulonglong currentItemHash) = 0;
};

// Fires only when the panel's current directory actually changes (not on every refresh, unlike
// PanelContentsChangedListener). Distinct from the per-tab back/forward history: a tab's owner uses this
// to maintain a navigation-independent log of visited locations.
struct CurrentPathChangedListener {
	virtual ~CurrentPathChangedListener() = default;

	// Called from setPath with the panel's list mutex held
	virtual void onCurrentPathChanged(Panel p, const QString& newPath) = 0;
};

class CPanel final
{
public:
	// NormalMode watches its folder, AllObjectsMode the tree under it; SearchResultsMode has no watch
	enum CurrentDisplayMode {NormalMode, AllObjectsMode, SearchResultsMode};

	void addPanelContentsChangedListener(PanelContentsChangedListener * listener);
	void addCurrentItemChangedListener(CurrentItemChangedListener * listener);
	void addCurrentPathChangedListener(CurrentPathChangedListener * listener);

	// wakeUiThread: may be empty. Must be thread-safe: runs after a listing that replaces a withdrawn list is queued for the UI thread.
	explicit CPanel(Panel position, CThreadPool& listingThreadPool, CThreadPool& statisticsThreadPool, qulonglong id, std::function<void()> wakeUiThread = {});
	~CPanel();

	[[nodiscard]] qulonglong id() const noexcept; // Stable per-tab identifier; never changes for this CPanel's lifetime

	// Seeds the navigation history when restoring a tab from saved settings.
	void restoreHistory(const std::vector<QString>& history);
	// Activates/deactivates this tab. An inactive tab holds no filesystem watch handle and doesn't list its folder at
	// all; activating arms the watch and lists the folder, which is also how it picks up what changed while inactive.
	void setActive(bool active);
	// Sets the current directory. An active tab lists it, landing on an accessible folder when it cannot be listed.
	// An inactive tab records an absolute path without reading the disk and returns Ok: setActive lists it.
	FileOperationResultCode setPath(const QString& path, FileListRefreshCause operation);
	// Navigates up the directory tree
	void navigateUp();
	// Go to the previous location from history whose folder can be listed
	bool navigateBack();
	// Go to the next location from history whose folder can be listed
	bool navigateForward();
	[[nodiscard]] const CHistoryList<QString>& history() const;
	// Flattens the current directory and displays all its child files on one level
	void showAllFilesFromCurrentFolderAndBelow();
	// Lists the paths that exist, in the deepest folder holding them all, else in the panel's folder. Starts with nothing selected.
	// A navigation leaves the list.
	void showSearchResults(QStringList paths);
	// Keeps renamed items, and the items under renamed folders, in the search results.
	// A view its watch does not keep current (watchKeepsViewCurrent()) lists again, once.
	// Each pair is an old and a new path, as CFileSystemObject::fullAbsolutePath().
	// Old paths are as before the whole batch: a chain (a->b, b->c) moves the result a to b, not to c.
	// New paths are as after the whole batch: an item renamed inside a renamed folder has the folder's new path.
	void itemsRenamed(const std::vector<std::pair<QString, QString>>& renamedPaths);
	[[nodiscard]] CurrentDisplayMode displayMode() const;
	// False for search results, and for a flattened view whose notifications may miss a change. UI thread only.
	[[nodiscard]] bool watchKeepsViewCurrent() const;
	// Switches to the appropriate directory and sets the cursor to the specified item
	bool goToItem(const CFileSystemObject& item);

	// Info on the dir this panel is currently set to
	[[nodiscard]] CFileSystemObject currentDirObject() const;
	[[nodiscard]] QString currentDirPathNative() const;
	[[nodiscard]] QString currentDirPathPosix() const;
	[[nodiscard]] QString currentDirName() const;

	void setCurrentItemHashForFolder(const QString& dir, qulonglong currentItemHash, bool notifyUi = true);
	// Returns hash of an item that was the last selected in the specified dir
	[[nodiscard]] qulonglong currentItemHashForFolder(const QString& dir) const;
	// Empty when the name filter hides it
	[[nodiscard]] CFileSystemObject currentItem() const;

	// Enumerates objects in the current directory
	void refreshFileList();
	// Invokes fn(folder, contents) under the list lock, or not at all if no committed listing belongs to the
	// current view. fn holds up this panel's refreshes, so it must be short.
	void readCommittedContents(const std::function<void(const QString& folder, const FileListHashMap& contents)>& fn) const;
	struct CommittedListing
	{
		std::vector<CFileSystemObject> items; // In no particular order
		QString folder;
		bool isCommitted = false; // False, with the other fields empty, while no committed listing belongs to the current view
	};
	[[nodiscard]] CommittedListing committedListing() const;
	// The files found so far by the flattened listing of the current view that is still being collected; empty when none is
	[[nodiscard]] std::optional<size_t> filesFoundByPendingFlattenedListing() const;
	// Advances on every setPath() and showAllFilesFromCurrentFolderAndBelow(), even to the folder already in view; a refresh keeps it.
	// Changes only on the UI thread.
	[[nodiscard]] uint64_t navigationId() const;

	[[nodiscard]] bool itemHashExists(qulonglong hash) const;
	[[nodiscard]] CFileSystemObject itemByHash(qulonglong hash) const;

// View criteria: a front end shows the listing through them, and the selection and the command targets below obey them
	// filterText: a filter field's text (see splitNameFilterField()), matched against full names ignoring case; empty shows every item.
	// Deselects the items it hides.
	void setNameFilter(const QString& filterText);
	[[nodiscard]] QString nameFilter() const;
	void setSorting(FileListSortField field, Qt::SortOrder order);
	[[nodiscard]] FileListSortField sortField() const;
	[[nodiscard]] Qt::SortOrder sortOrder() const;

// Selection: items of the committed listing, never [..] and never an item the name filter hides.
// A new listing keeps the selected items it still has at the same path, so a navigation to another folder clears it.
	// Ignores the hashes it cannot select
	void setItemsSelected(const std::vector<qulonglong>& hashes, bool selected);
	// Toggles every item it can select
	void invertSelection();
	// patternText: as setNameFilter's filterText. filesOnly leaves folders out; a bundle counts as a file.
	void setItemsSelectedByPattern(const QString& patternText, bool selected, bool filesOnly);
	// Adds the files whose extension equals the file itemHash's, ignoring case: without one, the files without one.
	// A bundle counts as a file. Nothing when itemHash is no file.
	void selectFilesWithExtensionOf(qulonglong itemHash);
	// Empty while the committed listing does not belong to the current view
	[[nodiscard]] std::vector<qulonglong> selectedItemHashes() const;
	// In display order
	[[nodiscard]] std::vector<CFileSystemObject> selectedItems() const;
	// selectedItems(), or with nothing selected the current item, unless that is [..] or hidden
	[[nodiscard]] std::vector<CFileSystemObject> selectedItemsOrCurrentItem() const;
	[[nodiscard]] FolderContentsSummary selectionSummary() const;
	// Over the whole listing, the items the name filter hides included. Empty while the committed listing does not belong to the current view.
	[[nodiscard]] std::optional<FolderContentsSummary> contentsSummary() const;
	// The selected items' paths, or with nothing selected the current item's, [..] included: shell-quoted, native, one per line.
	// Empty when there is no current item either.
	[[nodiscard]] QString selectedOrCurrentItemPathLines() const;

	// Calculates directory size, stores it in the corresponding CFileSystemObject and sends data change notification
	void displayDirSize(qulonglong dirHash);
	// The folders whose displayDirSize() calculation is running, with the bytes counted so far.
	// Empty when no calculation is queued or running; an empty vector while all of them are still queued.
	[[nodiscard]] std::optional<std::vector<std::pair<qulonglong /*hash*/, uint64_t>>> dirSizesBeingCalculated() const;

	void uiThreadTimerTick();

private:
	struct FileListUpdateRequest
	{
		uint64_t generation;
		QString path;
		CurrentDisplayMode displayMode;
		QStringList searchResultPaths; // SearchResultsMode only
		std::shared_ptr<std::atomic<size_t>> filesFound; // AllObjectsMode only: written by the scan, read by the UI thread
		// AllObjectsMode: the abort flag of the watch the listing arms before it scans, off the UI thread: arming walks the tree. Null: arms none.
		std::shared_ptr<const std::atomic<bool>> abortTreeWatch;
	};

	struct FolderResolution
	{
		CFileSystemObject folder;
		bool listable = false; // False when no candidate is: folder is then the panel's own, or the requested one if it had none
		bool isRequestedPathOrAncestor = false;
	};

	// The folder setPath(path) moves to: the first listable one of path and its ancestors, currentDir, history from its cursor
	// back, and home. Checks the candidates on disk through probe: recovery runs it on a worker.
	[[nodiscard]] static FolderResolution resolveFolder(const QString& path, const CFileSystemObject& currentDir, const CHistoryList<QString>& history, ListableFolderProbe& probe);
	void moveToFolder(FolderResolution resolution, FileListRefreshCause operation, CurrentDisplayMode displayMode = NormalMode);
	// Runs on the worker that found request's folder inaccessible
	void recoverFromInaccessibleFolder(const FileListUpdateRequest& request);

	[[nodiscard]] CFileSystemObject currentItemLocked() const;
	[[nodiscard]] bool isSelectableLocked(const CFileSystemObject& item) const;
	[[nodiscard]] std::vector<CFileSystemObject> selectedItemsInDisplayOrder(bool orCurrentItem) const;

	[[nodiscard]] FileListUpdateRequest beginFileListUpdateLocked(CurrentDisplayMode displayMode);
	[[nodiscard]] bool fileListUpdateIsCurrentLocked(const FileListUpdateRequest& request) const;
	[[nodiscard]] bool fileListBelongsToCurrentViewLocked() const;

	// step is -1 for back, +1 for forward. The history cursor stays where it was when no entry in that direction can be listed.
	bool navigateToNearestAccessibleHistoryEntry(ptrdiff_t step);

	// Advances the navigation id. cause: what the first contents notification after this navigation's listing reports.
	void beginNavigationLocked(FileListRefreshCause cause);
	void listCurrentView(bool armsTreeWatch);
	void enqueueFileListUpdate(FileListUpdateRequest request);
	void publishFileListIfCurrent(const FileListUpdateRequest& request, FileListHashMap&& items);
	// Hands the watch from a pool thread to the UI thread, which installs it and takes the changes. Drops both when the watch is stale.
	void handOverTreeWatch(std::unique_ptr<CFileSystemWatcher> watch, CFileSystemWatcher::Changes changes);
	void sendContentsChangedNotification();
	// Records the items of hashes as changed in _items: added, changed or removed. Requires the current view's committed listing.
	void commitItemChangesLocked(const std::vector<qulonglong>& hashes);
	[[nodiscard]] PanelContentsChange takeContentsChangeLocked();
	void enqueueContentsChangedNotificationLocked(uint64_t generation);
	void enqueueContentsInvalidatedNotificationLocked(uint64_t generation) const;
	[[nodiscard]] bool fileListGenerationIsCurrent(uint64_t generation) const;

	// UI thread only. A flattened view's listing arms its watch (FileListUpdateRequest::abortTreeWatch); search results have none.
	void watchView(const QString& path, CurrentDisplayMode displayMode);
	// Makes the tree watch stale, wherever it is, and ends its walk
	void dropTreeWatch();
	// Lets go of the watch's system handles now, and destroys it on the listing pool: the destruction waits for a running poll
	void discardTreeWatch(std::unique_ptr<CFileSystemWatcher> watch);
	// A flattened view applies the changed paths in place; the other views list again
	void applyWatchedChanges();
	// Reads the watch on the listing pool, which walks what appeared in the tree, and hands it back
	void startReadingTreeWatch();
	[[nodiscard]] bool watchedChangesUpdateCanStartLocked() const;
	// Rechecks the pending changed paths on the listing pool and commits what they hold now
	void startWatchedChangesUpdateLocked();
	void applyFlattenedListingRecheckLocked(FlattenedListingRecheck&& recheck);

	template <typename Functor>
	void execOnUiThread(Functor&& f, int tag = -1) const noexcept
	{
		_uiThreadQueue.enqueue(std::forward<Functor>(f), tag);
	}

private:
	CFileSystemObject                          _currentDirObject;
	CFileSystemWatcher                         _watcher; // NormalMode's
	std::unique_ptr<CFileSystemWatcher>        _treeWatch; // AllObjectsMode's; null while the listing pool arms or reads it. UI thread only.
	bool                                       _treeWatchReportsEveryChange = false; // As of when _treeWatch was last handed over. UI thread only.
	// The current tree watch's abort flag, null without one. Set when the tab stops watching the view: that watch is then stale. UI thread only.
	std::shared_ptr<std::atomic<bool>>         _abortTreeWatch;
	FileListHashMap                            _items;
	// The items committed in place since a contents notification last ran; nullopt when the next one must be full: a listing was committed since,
	// or the items exceeded the cap in commitItemChangesLocked(). Under _fileListAndCurrentDirMutex.
	std::optional<ankerl::unordered_dense::set<qulonglong, identity_hash>> _itemsChangedSinceNotification;
	// The cause the first contents notification after the current navigation's listing reports; later ones report refreshCauseOther.
	// Panel state, not part of the queued notification: a later notification replaces a queued one, and a refresh can replace the listing.
	// Under _fileListAndCurrentDirMutex.
	FileListRefreshCause                       _navigationCause = refreshCauseOther;
	bool                                       _navigationListingCommitted = true; // A listing was committed since the last navigation. Under _fileListAndCurrentDirMutex.
	// Folder sizes calculated on request, re-applied to every listing that still has the folder. Protected by _fileListAndCurrentDirMutex.
	ankerl::unordered_dense::map<qulonglong /*hash*/, uint64_t, identity_hash> _calculatedDirSizes;
	// Each running displayDirSize() task's counter, on the task's stack: removed as the task's frame unwinds. Protected by _fileListAndCurrentDirMutex.
	ankerl::unordered_dense::map<qulonglong /*hash*/, const std::atomic<uint64_t>*, identity_hash> _dirSizesBeingCalculated;
	size_t                                     _dirSizeCalculationsQueued = 0; // Not started yet. Protected by _fileListAndCurrentDirMutex.
	QStringList                                _searchResultPaths; // Under _fileListAndCurrentDirMutex; empty outside SearchResultsMode
	// AllObjectsMode: the changed paths the watch reported that no update has taken yet. Under _fileListAndCurrentDirMutex.
	ankerl::unordered_dense::map<QString, CFileSystemWatcher::ChangedPath, QStringHash, std::equal_to<>> _pendingWatchedChanges;
	bool                                       _watchedChangesUpdateRunning = false; // Under _fileListAndCurrentDirMutex
	std::chrono::steady_clock::time_point      _watchedChangesUpdateStart; // UI thread only
	// The current request's FileListUpdateRequest::filesFound until it publishes. Under _fileListAndCurrentDirMutex.
	std::shared_ptr<const std::atomic<size_t>> _filesFoundByPendingFlattenedListing;
	QString                                    _itemsSourcePath;
	CurrentDisplayMode                         _itemsSourceDisplayMode = NormalMode;
	uint64_t                                   _fileListGeneration = 0;
	uint64_t                                   _navigationId = 0;
	// Written only on the UI thread, under _fileListAndCurrentDirMutex: recovery copies it on a worker
	CHistoryList<QString>                      _history;
	// Protected by _fileListAndCurrentDirMutex so the plugin-facing current-item snapshot is coherent with the list.
	ankerl::unordered_dense::segmented_map<QString, qulonglong /*hash*/, QStringHash> _currentItemHashForFolder;
	// The selection and the view criteria are protected by _fileListAndCurrentDirMutex: plugins read the selection from
	// worker threads, and committing a listing on a worker prunes it
	ankerl::unordered_dense::set<qulonglong, identity_hash> _selectedItemHashes;
	QString                                    _nameFilterText;
	FileNameFilter                             _nameFilter;
	FileListSortField                          _sortField = FileListSortField::Extension; // A new tab's sorting
	Qt::SortOrder                              _sortOrder = Qt::AscendingOrder;
	CallbackCaller<PanelContentsChangedListener> _panelContentsChangedListeners;
	CallbackCaller<CurrentItemChangedListener> _currentItemChangedListeners;
	CallbackCaller<CurrentPathChangedListener> _currentPathChangedListeners;
	const Panel                                _panelPosition;
	const qulonglong                           _id; // Stable identity for this tab; assigned by CController. Distinct from _taskTag below.
	const uint64_t                             _taskTag; // Unique per panel; tags this panel's tasks in the shared pools so they can be retired when the panel is destroyed
	CurrentDisplayMode                         _currentDisplayMode = NormalMode;
	bool                                       _active = false;

	// Both pools are owned by CController and shared by all panels; this panel's tasks in either carry _taskTag
	CThreadPool&                               _listingThreadPool; // File list updates only, so other work cannot delay a listing
	CThreadPool&                               _statisticsThreadPool; // Folder size calculations
	const std::function<void()>                _wakeUiThread;
	mutable CExecutionQueue                    _uiThreadQueue;
	mutable std::recursive_mutex               _fileListAndCurrentDirMutex;
	// Signals this panel's background scans to bail out. Currently set only during destruction, so retiring
	// the pool tasks doesn't block on a full recursive scan; usable by any future need to abort background work.
	std::atomic<bool>                          _abortBackgroundTasks{false};
};
