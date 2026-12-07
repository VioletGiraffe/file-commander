#include "cvolumeenumerator.h"
#include "filesystemhelperfunctions.h"

// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QDebug>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

// Null when no volume holds the path
static const VolumeInfo* volumeHoldingPath(const std::vector<VolumeInfo>& volumes, const QString& path)
{
#ifdef _WIN32
	// By spelling: a substituted drive shares its volume's identity, and reading an identity opens the drive.
	const auto volume = std::ranges::find_if(volumes, [&path](const VolumeInfo& item) {
		const QString& root = item.rootObjectInfo.fullAbsolutePath();
		return !root.isEmpty() && path.startsWith(root, Qt::CaseInsensitive);
	});
	return volume != volumes.end() ? &*volume : nullptr;
#else
	// By device: a path reached through a link into another mount belongs to that mount's volume.
	const auto device = deviceIdForPath(path);
	if (!device)
		return nullptr;

	// Volumes can share a device, as the "home" shortcut does with the root: the deepest one holding the path wins.
	const VolumeInfo* match = nullptr;
	qsizetype matchedRootLength = -1;
	for (const VolumeInfo& item : volumes)
	{
		if (item.deviceId != device)
			continue;

		const QString& root = item.rootObjectInfo.fullAbsolutePath();
		const qsizetype rootLength = path.startsWith(root) ? root.length() : 0;
		if (rootLength > matchedRootLength)
		{
			match = &item;
			matchedRootLength = rootLength;
		}
	}

	return match;
#endif
}

CVolumeEnumerator::PollPlan::PollPlan(const std::vector<VolumeInfo>& previousVolumes, std::vector<uint64_t> idsRefreshedEveryPoll, const bool fullPoll) noexcept :
	_previousVolumes{ previousVolumes },
	_idsRefreshedEveryPoll{ std::move(idsRefreshedEveryPoll) },
	_fullPoll{ fullPoll }
{
}

const VolumeInfo* CVolumeEnumerator::PollPlan::previousVolume(const CFileSystemObject& root) const noexcept
{
	const auto volume = std::ranges::find(_previousVolumes, root.hash(), &VolumeInfo::id);
	return volume != _previousVolumes.end() ? &*volume : nullptr;
}

CVolumeEnumerator::VolumeQuery CVolumeEnumerator::PollPlan::query(const VolumeInfo* previousVolume) const noexcept
{
	if (_fullPoll || !previousVolume || !previousVolume->isReady)
		return VolumeQuery::Full;

	return std::ranges::find(_idsRefreshedEveryPoll, previousVolume->id()) != _idsRefreshedEveryPoll.end() ? VolumeQuery::FreeSpace : VolumeQuery::None;
}

// A notification replaces a pending one of the same significance only, so an insignificant change cannot discard a significant one
enum {
	SignificantChangeTag,
	InsignificantChangeTag
};

CVolumeEnumerator::CVolumeEnumerator() : _enumeratorThread(_updateInterval, "CVolumeEnumerator thread")
{
	_timer = new QTimer{ this };
	// Setting up the timer to fetch the notifications from the queue and execute them on this thread
	connect(_timer, &QTimer::timeout, this, [this](){
		_notificationsQueue.exec();
	});
	_timer->start(_updateInterval / 3);
}

void CVolumeEnumerator::addObserver(IVolumeListObserver *observer)
{
	assert_r(std::find(_observers.begin(), _observers.end(), observer) == _observers.end());
	_observers.push_back(observer);
}

void CVolumeEnumerator::removeObserver(IVolumeListObserver *observer)
{
	std::erase(_observers, observer);
}

// Returns the drives found
std::vector<VolumeInfo> CVolumeEnumerator::volumes() const
{
	std::lock_guard lock{ _mutexForDrives };

	return _volumes;
}

std::optional<VolumeInfo> CVolumeEnumerator::volumeById(uint64_t id) const noexcept
{
	std::lock_guard lock{ _mutexForDrives };
	for (const auto& info: _volumes)
	{
		if (info.id() == id)
			return info;
	}

	return {};
}

std::optional<VolumeInfo> CVolumeEnumerator::volumeForPath(const QString& path) const
{
	// Matched on a copy: outside Windows the match stats the path, which can block on a network volume
	const auto volumes = this->volumes();
	if (const VolumeInfo* volume = volumeHoldingPath(volumes, path))
		return *volume;

	return {};
}

void CVolumeEnumerator::setVolumesRefreshedEveryPoll(std::vector<QString> paths)
{
	std::lock_guard lock{ _pathsRefreshedEveryPollMutex };
	_pathsRefreshedEveryPoll = std::move(paths);
}

void CVolumeEnumerator::updateSynchronously()
{
	enumerateVolumes(false);
}

void CVolumeEnumerator::startEnumeratorThread()
{
	// Starting the worker thread that actually enumerates the volumes
	_enumeratorThread.start([this]() {
		enumerateVolumes(true);
	}, 4000);
}

void CVolumeEnumerator::shutdown()
{
	_timer->stop();
	_enumeratorThread.terminate();
	_notificationsQueue.clear();
	_observers.clear();
}

// Refresh the list of available volumes
void CVolumeEnumerator::enumerateVolumes(bool async)
{
	const bool fullPoll = !async || ++_pollsSinceFullPoll >= _fullPollInterval;
	if (fullPoll)
		_pollsSinceFullPoll = 0;

	// Only this function writes _volumes, so the copy stays the previous poll's result
	const std::vector<VolumeInfo> previousVolumes = volumes();
	std::vector<QString> pathsRefreshedEveryPoll;
	{
		std::lock_guard lock{ _pathsRefreshedEveryPollMutex };
		pathsRefreshedEveryPoll = _pathsRefreshedEveryPoll;
	}

	std::vector<uint64_t> idsRefreshedEveryPoll;
	for (const QString& path : pathsRefreshedEveryPoll)
	{
		if (const VolumeInfo* volume = volumeHoldingPath(previousVolumes, path))
			idsRefreshedEveryPoll.push_back(volume->id());
	}

	std::vector<QString> failureMessages;
	auto newDrives = enumerateVolumesImpl(PollPlan{ previousVolumes, std::move(idsRefreshedEveryPoll), fullPoll }, failureMessages);

	std::lock_guard lock{ _mutexForDrives };

	for (QString& message : failureMessages)
	{
		if (std::ranges::find(_lastFailureMessages, message) != _lastFailureMessages.end())
			continue;

		qInfo().noquote() << message;
		// Between full polls a failure is kept until the next one: the volumes skipped meanwhile report nothing
		if (!fullPoll)
			_lastFailureMessages.push_back(std::move(message));
	}
	if (fullPoll)
		_lastFailureMessages = std::move(failureMessages);

	VolumeInfo::ComparisonResult levelOfChange = newDrives.size() != _volumes.size() ? VolumeInfo::DifferentObject : VolumeInfo::Equal;
	if (levelOfChange == VolumeInfo::Equal)
	{
		for (size_t i = 0, n = _volumes.size(); i < n; ++i)
		{
			const auto comparisonResult = newDrives[i].compare(_volumes[i]);
			levelOfChange = std::max(levelOfChange, comparisonResult);
		}
	}

	if (!async || levelOfChange != VolumeInfo::Equal)
	{
		_volumes = std::move(newDrives);
		notifyObservers(async, levelOfChange > VolumeInfo::InsignificantChange);
	}
}

// Calls all the registered observers with the latest list of drives found
void CVolumeEnumerator::notifyObservers(bool async, bool significantChange) const
{
	// This method is called from the worker thread
	// Queuing the code to be executed on the thread where CVolumeEnumerator was created

	_notificationsQueue.enqueue([this, significantChange]() {
		for (const auto& observer : _observers)
			observer->volumesChanged(significantChange);
	}, significantChange ? SignificantChangeTag : InsignificantChangeTag);

	if (!async)
		_notificationsQueue.exec();
}
