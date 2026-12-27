#pragma once

#include "iconschangedlistener.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "hash/hash_functors.hpp"
#include "qtcore_helpers/qstring_hash.hpp"
#include "threading/cexecutionqueue.h"
#include "threading/cthreadpool.h"
#include "utility/callback_caller.hpp"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QCache>
#include <QIcon>
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <stdint.h>
#include <vector>

class CFileSystemObject;

// The OS's thumbnails of files for the file lists and the plugins, made on a pool of its own and cached. Every public method belongs to the UI thread.
// Linux and FreeBSD: the freedesktop.org cache, and the installed thumbnailers for the missing ones.
class CThumbnailProvider
{
public:
	CThumbnailProvider();
	// Kills the running thumbnailers on Linux and FreeBSD, then waits for the thumbnails being made: Windows and macOS cannot cancel one
	~CThumbnailProvider();

	CThumbnailProvider(const CThumbnailProvider&) = delete;
	CThumbnailProvider& operator=(const CThumbnailProvider&) = delete;

	// The thumbnail requestThumbnail() made with the same pixelSize, if it is cached; otherwise null
	[[nodiscard]] QIcon cachedThumbnail(const CFileSystemObject& object, int pixelSize);
	// Makes the thumbnail in the background, for a square of pixelSize device pixels, and listeners hear when it arrives.
	// Painted into a smaller square, it is scaled from the system's original. Nothing if it is cached or requested already,
	// for a folder, for a file known to have no thumbnail, and on Windows for a type without a thumbnail provider.
	void requestThumbnail(const CFileSystemObject& object, int pixelSize);
	// For a caller that needs one answer: see CPluginProxy::requestThumbnail(). Also tries a file known to have no thumbnail again.
	void requestThumbnail(const CFileSystemObject& object, int pixelSize, std::function<void(const QIcon& thumbnail)> onReady);

	// Forgets every thumbnail and every file known to have none, and has the listeners repaint. The requests in flight stay.
	void dropCache();

	// Rereads whether a thumbnail made on a cache miss is stored in the system's cache
	void settingsChanged();

	void addThumbnailsChangedListener(IconsChangedListener* listener);
	void removeThumbnailsChangedListener(IconsChangedListener* listener);

	// Moves made thumbnails into the cache and notifies the listeners. Driven by CMainWindow's UI thread timer.
	void uiThreadTimerTick();

private:
	struct Request {
		QString path;
		uint64_t key = 0; // fileKey and pixelSize
		uint64_t fileKey = 0; // The file's path and modification time
		qulonglong objectHash = 0;
		int pixelSize = 0;
	};

	struct MadeThumbnail {
		std::optional<QImage> image; // As the system returned it. Empty if making it failed; null if the file has no thumbnail
		QImage scaledImage; // Fitting in a square of pixelSize
		uint64_t key = 0;
		uint64_t fileKey = 0;
		qulonglong objectHash = 0;
		int pixelSize = 0;
	};

#ifdef _WIN32
	// Remembered per extension
	[[nodiscard]] bool typeHasThumbnailProvider(const CFileSystemObject& object);
#endif
	// A pool task: takes the newest request, so the rows on screen come first. Nothing if no request is left.
	void makeNewestRequestedThumbnail();
	void deliverMadeThumbnails();
	// Null if making it failed or if the file has none, which is remembered
	[[nodiscard]] QIcon cacheMadeThumbnail(MadeThumbnail& thumbnail);

private:
	QCache<uint64_t, QIcon> _thumbnailByKey; // The cost is the size in bytes of the original and of the copy on screen
	ankerl::unordered_dense::set<uint64_t, identity_hash> _filesWithoutThumbnail; // By file key
	// A key stays here from the moment it is queued until its result is delivered, so that a second request for a row still
	// waiting doesn't queue it again.
	ankerl::unordered_dense::set<uint64_t, identity_hash> _requestedKeys;
	ankerl::unordered_dense::map<uint64_t, std::vector<std::function<void(const QIcon&)>>, identity_hash> _callbacksByRequestedKey;
#ifdef _WIN32
	ankerl::unordered_dense::map<QString, bool, QStringHash, std::equal_to<>> _typeHasProviderByExtension;
#endif

	CallbackCaller<IconsChangedListener> _thumbnailsChangedListeners;
	CExecutionQueue _uiThreadQueue;

	// Both containers below are shared with the pool's tasks.
	std::mutex _queueMutex;
	std::deque<Request> _pendingRequests; // The newest last
	std::vector<MadeThumbnail> _madeThumbnails;
	std::atomic_bool _cancelThumbnails{ false }; // Set by the destructor
	std::atomic_bool _storeThumbnails{ true }; // Read by the pool's tasks

	// Last: destroyed first, its tasks use the members above
	CThreadPool _pool;
};
