#include "cdirectorysnapshotpoller.h"


// Submodule includes
#include "qt_paths.hpp" // thin_io

#include <utility>

CDirectorySnapshotPoller::CDirectorySnapshotPoller(unsigned int periodMs) :
	_periodicThread{ periodMs, "CDirectorySnapshotPoller thread" }
{
}

CDirectorySnapshotPoller::~CDirectorySnapshotPoller()
{
	_periodicThread.terminate();
}

void CDirectorySnapshotPoller::setPathToWatch(const QString& path)
{
	// Created outside the lock: it opens the folder
	auto volumeGuard = path.isEmpty() ? nullptr : std::make_shared<thin_io::volume_eject_guard>(thin_io::volume_eject_guard::watch(thin_io::native_path(path).data()));
	{
		std::lock_guard locker{ _mutex };
		_pathToWatch = path;
		++_pathGeneration;
		_bChangeDetected = false;
		_volumeGuard.swap(volumeGuard);
	}
	// The previous guard is destroyed outside the lock: unregistering waits for its volume callback in progress
	volumeGuard.reset();

	if (path.isEmpty())
	{
		if (_threadStarted)
			_periodicThread.pause(); // Nothing to watch: park the thread instead of letting it poll for no reason.
	}
	else if (std::exchange(_threadStarted, true))
		_periodicThread.resume(); // No-op if it wasn't paused (e.g. just navigating within the already-active tab).
	else
	{
		_periodicThread.start([this] {
			onCheckForChanges();
		}, 100 /* delay before start*/);
	}
}

bool CDirectorySnapshotPoller::changesDetected() noexcept
{
	bool expected = true;
	return _bChangeDetected.compare_exchange_strong(expected, false);
}

void CDirectorySnapshotPoller::onCheckForChanges()
{
	QString pathToWatch;
	uint64_t pathGeneration;
	std::shared_ptr<thin_io::volume_eject_guard> volumeGuard;
	{
		std::lock_guard locker{ _mutex };
		if (_pathToWatch.isEmpty())
			return;

		pathToWatch = _pathToWatch;
		pathGeneration = _pathGeneration;
		volumeGuard = _volumeGuard;
	}

	std::optional<thin_io::directory_snapshot> snapshot;
	{
		const auto access = volumeGuard->begin_access();
		if (!access)
			return; // The volume is being ejected, or is gone
		snapshot = snapshotDirectory(pathToWatch);
	}
	processChangesAndNotifySubscribers(std::move(snapshot), pathGeneration);
}

// Baseline and poll scans must use the same listing_detail, else every poll diffs against a differently-built
// baseline and reports phantom changes. Sharing this call guarantees it.
std::optional<thin_io::directory_snapshot> CDirectorySnapshotPoller::snapshotDirectory(const QString& path)
{
	auto snapshot = thin_io::directory_snapshot::take(thin_io::native_path(path).data(), thin_io::listing_detail::full);
	if (!snapshot)
		return {};

	return std::move(*snapshot);
}

void CDirectorySnapshotPoller::processChangesAndNotifySubscribers(std::optional<thin_io::directory_snapshot>&& newState, uint64_t pathGeneration)
{
	std::lock_guard locker{ _mutex };
	if (_pathToWatch.isEmpty() || pathGeneration != _pathGeneration)
		return;

	// captureBaselineState() writes _previousState from another thread, so this comparison can't be hoisted out of the lock.
	// A first baseline after a skipped one may hide a change made since the caller's listing.
	const bool baselined = _previousStateGeneration == pathGeneration;
	if (baselined ? newState != _previousState : _skippedBaselineGeneration == pathGeneration)
		_bChangeDetected = true;

	_previousState.swap(newState);
	_previousStateGeneration = pathGeneration;
}

void CDirectorySnapshotPoller::captureBaselineState()
{
	uint64_t pathGeneration;
	QString pathToWatch;
	std::shared_ptr<thin_io::volume_eject_guard> volumeGuard;
	{
		std::lock_guard locker{ _mutex };
		// Nothing watched, or the current path is already baselined (here or by the poll thread); advancing it is
		// the poll loop's job.
		if (_pathToWatch.isEmpty() || _previousStateGeneration == _pathGeneration)
			return;

		pathToWatch = _pathToWatch;
		pathGeneration = _pathGeneration;
		volumeGuard = _volumeGuard;
	}

	// Scanned without the lock: it can block on a slow volume, and holding the lock would stall the other watcher methods.
	std::optional<thin_io::directory_snapshot> snapshot;
	{
		const auto access = volumeGuard->begin_access();
		if (!access)
		{
			// The volume is being ejected, or is gone
			std::lock_guard locker{ _mutex };
			_skippedBaselineGeneration = pathGeneration;
			return;
		}
		snapshot = snapshotDirectory(pathToWatch);
	}

	std::lock_guard locker{ _mutex };
	// Discard if a navigation superseded us mid-scan, or a baseline landed meanwhile - clobbering it could
	// re-hide an already-detected change.
	if (_pathGeneration != pathGeneration || _previousStateGeneration == pathGeneration)
		return;

	_previousState.swap(snapshot);
	_previousStateGeneration = pathGeneration;
}
