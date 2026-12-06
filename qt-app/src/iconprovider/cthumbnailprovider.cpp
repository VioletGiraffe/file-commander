#include "cthumbnailprovider.h"

#include "cfilesystemobject.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "hash/wheathash.hpp"
#include "threading/thread_helpers.h"

#if defined _WIN32 || defined __APPLE__
#include "system/systemthumbnail.hpp"
#endif


DISABLE_COMPILER_WARNINGS
#include <QPixmap>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>

enum { DeliverThumbnailsTag };

// Several screens of rows. A request dropped here is made again the next time its row is painted.
static constexpr size_t maxPendingRequests = 256;
static constexpr qsizetype cacheBudgetBytes = qsizetype{ 256 } * 1024 * 1024;
// A flat cap with a wholesale flush: an entry is 8 bytes
static constexpr size_t maxRememberedFilesWithoutThumbnail = 32768;

[[nodiscard]] static inline uint32_t workerCount()
{
	// Max = 4, min = 2 if there are at least 2 logical CPUs
	const auto cpuInfo = CpuCount::get();
	const auto minCount = cpuInfo.logicalProcessorCount() >= 2 ? 2u : 1u;
	return std::clamp(CpuCount::get().physicalCoreCount(), minCount, 4u);
}

#if defined _WIN32 || defined __APPLE__
// Null if the file has no thumbnail
[[nodiscard]] static QImage makeThumbnail(const QString& path, const int pixelSize)
{
	const auto thumbnail = systemThumbnail(std::filesystem::path{ path.toStdU16String() }.make_preferred(), static_cast<uint32_t>(pixelSize), ThumbnailSource::CacheOrExtract);
	if (!thumbnail)
		return {};

	const QImage image{ reinterpret_cast<const uchar*>(thumbnail->pixels.data()), static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied };
	// Copied either way: the image does not own the pixels. Windows returns the size its cache stores, which can be larger.
	if (image.width() <= pixelSize && image.height() <= pixelSize)
		return image.copy();

	return image.scaled(pixelSize, pixelSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
#endif

CThumbnailProvider::CThumbnailProvider() :
	_thumbnailByKey{ cacheBudgetBytes },
	_pool{ workerCount(), "Thumbnail pool" }
{
}

CThumbnailProvider::~CThumbnailProvider()
{
	// The pool's queued tasks then find nothing to do; its destructor waits for the running ones
	std::lock_guard locker{ _queueMutex };
	_pendingRequests.clear();
}

// A new modification time makes a new key, so a changed file's old thumbnail is never shown
[[nodiscard]] static uint64_t fileKeyOf(const CFileSystemObject& object)
{
	return wheathash64v(object.modificationTime(), object.hash());
}

QIcon CThumbnailProvider::cachedThumbnail(const CFileSystemObject& object, const int pixelSize)
{
	const QIcon* const cached = object.isFile() ? _thumbnailByKey.object(wheathash64v(pixelSize, fileKeyOf(object))) : nullptr;
	return cached ? *cached : QIcon{};
}

void CThumbnailProvider::requestThumbnail(const CFileSystemObject& object, const int pixelSize)
{
#if defined _WIN32 || defined __APPLE__
	if (!object.isFile() || pixelSize <= 0)
		return;

	const uint64_t fileKey = fileKeyOf(object);
	const uint64_t key = wheathash64v(pixelSize, fileKey);
	if (_filesWithoutThumbnail.contains(fileKey) || _thumbnailByKey.contains(key) || _requestedKeys.contains(key))
		return;

#ifdef _WIN32
	if (!typeHasThumbnailProvider(object))
		return;
#endif

	_requestedKeys.insert(key);
	{
		std::lock_guard locker{ _queueMutex };
		_pendingRequests.push_back(Request{ object.fullAbsolutePath(), key, fileKey, object.hash(), pixelSize });
		if (_pendingRequests.size() > maxPendingRequests)
		{
			// The oldest request is the one a scroll has most likely carried off screen already
			_requestedKeys.erase(_pendingRequests.front().key);
			_pendingRequests.pop_front();
		}
	}

	_pool.enqueue([this] { makeNewestRequestedThumbnail(); });
#else
	(void)object;
	(void)pixelSize;
#endif
}

void CThumbnailProvider::dropCache()
{
	_thumbnailByKey.clear();
	_filesWithoutThumbnail.clear();
	_thumbnailsChangedListeners.invokeCallback(&IconsChangedListener::onAllIconsChanged);
}

void CThumbnailProvider::addThumbnailsChangedListener(IconsChangedListener* listener)
{
	_thumbnailsChangedListeners.addSubscriber(listener);
}

void CThumbnailProvider::removeThumbnailsChangedListener(IconsChangedListener* listener)
{
	_thumbnailsChangedListeners.removeSubscriber(listener);
}

void CThumbnailProvider::uiThreadTimerTick()
{
	_uiThreadQueue.exec();
}

#ifdef _WIN32
bool CThumbnailProvider::typeHasThumbnailProvider(const CFileSystemObject& object)
{
	const QStringView extension = object.extension();
	if (const auto it = _typeHasProviderByExtension.find(extension); it != _typeHasProviderByExtension.end())
		return it->second;

	const bool hasProvider = hasThumbnailProvider(std::filesystem::path{ object.fullAbsolutePath().toStdU16String() });
	_typeHasProviderByExtension.emplace(extension.toString(), hasProvider);
	return hasProvider;
}
#endif

void CThumbnailProvider::makeNewestRequestedThumbnail()
{
	Request request;
	{
		std::lock_guard locker{ _queueMutex };
		if (_pendingRequests.empty())
			return;

		request = std::move(_pendingRequests.back());
		_pendingRequests.pop_back();
	}

	MadeThumbnail made{ .key = request.key, .fileKey = request.fileKey, .objectHash = request.objectHash };
#if defined _WIN32 || defined __APPLE__
	// Contained, so that the request is cleared on the UI thread: allocating an image can throw
	try
	{
		made.image = makeThumbnail(request.path, request.pixelSize);
	}
	catch (const std::exception& e)
	{
		assert_unconditional_r(std::string{ "Exception making a thumbnail: " } + e.what());
	}
#endif

	{
		std::lock_guard locker{ _queueMutex };
		_madeThumbnails.push_back(std::move(made));
	}

	// Tagged: the thumbnails made between two UI ticks are delivered together
	_uiThreadQueue.enqueue([this] { deliverMadeThumbnails(); }, DeliverThumbnailsTag);
}

void CThumbnailProvider::deliverMadeThumbnails()
{
	std::vector<MadeThumbnail> made;
	{
		std::lock_guard locker{ _queueMutex };
		made.swap(_madeThumbnails);
	}

	std::vector<qulonglong> changedObjects;
	for (MadeThumbnail& thumbnail : made)
	{
		// Cleared only here, so a thumbnail that failed is requested again the next time its row is painted
		_requestedKeys.erase(thumbnail.key);
		if (!thumbnail.image)
			continue;

		if (thumbnail.image->isNull())
		{
			if (_filesWithoutThumbnail.size() >= maxRememberedFilesWithoutThumbnail) [[unlikely]]
				_filesWithoutThumbnail.clear();

			_filesWithoutThumbnail.insert(thumbnail.fileKey);
			continue;
		}

		const qsizetype cost = thumbnail.image->sizeInBytes();
		_thumbnailByKey.insert(thumbnail.key, new QIcon{ QPixmap::fromImage(std::move(*thumbnail.image)) }, cost);
		changedObjects.push_back(thumbnail.objectHash);
	}

	if (!changedObjects.empty())
		_thumbnailsChangedListeners.invokeCallback(&IconsChangedListener::onIconsChanged, changedObjects);
}
