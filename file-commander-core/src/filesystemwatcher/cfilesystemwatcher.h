#pragma once

#include "cdirectorysnapshotpoller.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "directory_watcher.hpp" // thin_io
#include "filesystem_error.hpp" // thin_io


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

// Detects changes among one folder's entries, or in the whole tree under it, through the system's change notifications.
// A tree's watch follows its folder links, as the flattened listing does.
// Polls the folder instead, or as well, where notifications cannot be set up or may miss changes (thin_io::watch_coverage::partial);
// the poll never covers subfolders.
// Every call but captureBaselineState() comes from one thread at a time, not always the same one.
class CFileSystemWatcher
{
public:
	struct ChangedPath
	{
		QString path; // Absolute, '/'-separated, without a trailing separator
		bool contentsMayBeNew = false;  // Created or renamed to: a folder here may hold entries no event reports
		bool contentsMayBeGone = false; // Removed or renamed from, not known to be a file: entries under it may be gone unreported
	};

	struct Changes
	{
		bool rescan = false; // Changes may have gone unreported: the whole tree must be listed again. paths is then empty.
		std::vector<ChangedPath> paths; // Each path once
	};

	// Watches the folder's own entries. An empty path releases the watch.
	void setPathToWatch(const QString& path);
	// Watches the tree. Walks all of it; where the folder is polled, takes the poll's baseline.
	// abortWalks: setting it, from any thread, ends this walk and takeChanges()'s early. The watch then misses changes.
	void setTreeToWatch(const QString& path, std::shared_ptr<const std::atomic<bool>> abortWalks);
	// Whether the flag given to setTreeToWatch() is set
	[[nodiscard]] bool walksAborted() const noexcept { return _abortWalks && *_abortWalks; }
	// See CDirectorySnapshotPoller::captureBaselineState(); does nothing while the folder isn't polled.
	void captureBaselineState();
	// Whether anything changed since the last call. A watch released for an eject ends silently.
	[[nodiscard]] bool changesDetected();
	// A tree's changes since the last call, path by path. A watch released for an eject ends silently.
	// Walks what appeared in the tree, and the whole tree after lost events or when the folder is watched again.
	[[nodiscard]] Changes takeChanges();
	// Whether takeChanges() has anything to do. Reads no disk.
	[[nodiscard]] bool hasChangesToTake();
	// False while a change may go unreported: no notifications, or notifications with partial coverage
	[[nodiscard]] bool notificationsReportEveryChange() const;

private:
	[[nodiscard]] thin_io::filesystem_result<thin_io::directory_watcher> openNotifications() const;
	void useNotifications(thin_io::directory_watcher&& notifications);
	void watchCurrentPath();
	void pollInsteadOfNotifications(const thin_io::filesystem_error& error);
	// Coverage can turn partial while the watch runs, as when the folder's parent cannot be watched again after an eject
	void pollIfCoverageTurnedPartial();
	void setFolderPolled(bool polled);
	// True when the watch is armed again: nothing reported the changes made while the folder was unwatched
	[[nodiscard]] bool rewatchIfFolderIsBack();
	// Re-arms or polls as the stop's reason requires. False when the end must not count as a change.
	[[nodiscard]] bool endNotifications(const thin_io::watch_event& stop);
	// False when the events end with a stop that must not count as a change
	[[nodiscard]] bool collectChangedPaths(const std::vector<thin_io::watch_event>& events, Changes& changes);

private:
	QString _watchedPath;
	bool _recursive = false;
	std::shared_ptr<const std::atomic<bool>> _abortWalks; // Null for a folder's watch. Must outlive _notifications.
	std::optional<thin_io::directory_watcher> _notifications;
	CDirectorySnapshotPoller _poller;
	bool _polled = false; // Whether _poller watches _watchedPath
	// The folder left its path on a local volume: notifications are retried on every changesDetected() or takeChanges() until it is back.
	bool _rewatchPending = false;
};
