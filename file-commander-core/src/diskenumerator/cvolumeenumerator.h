#pragma once

#include "volumeinfo.hpp"


// Submodule includes
#include "threading/cexecutionqueue.h"
#include "threading/cperiodicexecutionthread.h"


DISABLE_COMPILER_WARNINGS
#include <qobject.h>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <mutex>
#include <optional>
#include <utility>
#include <vector>

class QTimer;

// Lists all the volumes available on a target machine
class CVolumeEnumerator final : public QObject
{
public:
	CVolumeEnumerator();

	void startEnumeratorThread();
	void shutdown();

	// Volumes list observer interface
	class IVolumeListObserver
	{
	public:
		virtual ~IVolumeListObserver() = default;
		virtual void volumesChanged(bool significantChange) noexcept = 0;
	};

	// Adds the observer
	void addObserver(IVolumeListObserver * observer);
	// Removes the observer
	void removeObserver(IVolumeListObserver * observer);
	// Returns the drives found
	[[nodiscard]] std::vector<VolumeInfo> volumes() const;
	[[nodiscard]] std::optional<VolumeInfo> volumeById(uint64_t id) const noexcept;
	// The listed volume holding the path, spelled as CFileSystemObject::fullAbsolutePath(). Outside Windows: stats the path.
	[[nodiscard]] std::optional<VolumeInfo> volumeForPath(const QString& path) const;

	// Every poll reads the free space of the volumes holding these paths. Other volumes are read on every _fullPollInterval-th poll.
	// Paths are spelled as CFileSystemObject::fullAbsolutePath(). Thread-safe.
	void setVolumesRefreshedEveryPoll(std::vector<QString> paths);

	// Forces an update in this thread
	void updateSynchronously();

private:
	// How a poll reads one volume
	enum class VolumeQuery {
		None,      // The previous poll's entry is reused
		FreeSpace, // The previous poll's entry, with its sizes read again
		Full
	};

	// One poll's plan for enumerateVolumesImpl()
	// previousVolume() matches by VolumeInfo::id(): every poll must build a volume's root with CFileSystemObject::unverifiedDirectory() from the same path.
	class PollPlan {
	public:
		// idsRefreshedEveryPoll: VolumeInfo::id() of the volumes read on every poll
		PollPlan(const std::vector<VolumeInfo>& previousVolumes, std::vector<uint64_t> idsRefreshedEveryPoll, bool fullPoll) noexcept;

		// Null when the previous poll did not list the volume
		[[nodiscard]] const VolumeInfo* previousVolume(const CFileSystemObject& root) const noexcept;
		[[nodiscard]] const std::vector<VolumeInfo>& previousVolumes() const noexcept { return _previousVolumes; }

		// Appends the volume as query() decides; queryFully() and readSpace() touch the volume, nothing else here does.
		// readSpace(VolumeInfo&): updates the sizes, false on failure, which falls back to queryFully().
		// queryFully(): empty when the volume is to be left out.
		template <typename ReadSpace, typename QueryFully>
		void appendVolume(std::vector<VolumeInfo>& volumes, const VolumeInfo* previousVolume, ReadSpace&& readSpace, QueryFully&& queryFully) const
		{
			switch (query(previousVolume))
			{
			case VolumeQuery::None:
				volumes.push_back(*previousVolume);
				return;
			case VolumeQuery::FreeSpace:
				if (VolumeInfo info = *previousVolume; readSpace(info))
				{
					volumes.push_back(std::move(info));
					return;
				}
				break;
			case VolumeQuery::Full:
				break;
			}

			if (VolumeInfo info = queryFully(); !info.isEmpty())
				volumes.push_back(std::move(info));
		}

	private:
		// previousVolume: null when the previous poll did not list the volume
		[[nodiscard]] VolumeQuery query(const VolumeInfo* previousVolume) const noexcept;

	private:
		const std::vector<VolumeInfo>& _previousVolumes;
		const std::vector<uint64_t> _idsRefreshedEveryPoll;
		const bool _fullPoll;
	};

	// Refresh the list of available volumes
	void enumerateVolumes(bool async);

	// Calls all the registered observers with the latest list of drives found
	void notifyObservers(bool async, bool significantChange) const;

	// Leaves out the volumes it fails to query, and appends a message per failed query to failureMessages
	[[nodiscard]] static std::vector<VolumeInfo> enumerateVolumesImpl(const PollPlan& plan, std::vector<QString>& failureMessages);

private:
	std::vector<VolumeInfo> _volumes;
	// A failure is logged only when neither the previous full poll nor a poll since reported it
	std::vector<QString> _lastFailureMessages; // Guarded by _mutexForDrives
	mutable std::recursive_mutex _mutexForDrives; // Has to be recursive:
	// enumerateVolumes() can be called synchronously through updateSynchronously(), and then drives() getter will fail to acquire the mutex unless it's recursive

	std::mutex _pathsRefreshedEveryPollMutex; // Never held while calling out
	std::vector<QString> _pathsRefreshedEveryPoll;
	unsigned int _pollsSinceFullPoll = 0; // Only enumerateVolumes() touches it

	std::vector<IVolumeListObserver*> _observers;
	mutable CExecutionQueue          _notificationsQueue;
	CPeriodicExecutionThread         _enumeratorThread;
	QTimer*                          _timer = nullptr;

	static constexpr unsigned int _updateInterval = 1000; // ms
	static constexpr unsigned int _fullPollInterval = 10; // Polls
};
