#include "ciconprovider.h"

#include "ciconproviderimpl.h"
#include "cfilesystemobject.h"
#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "hash/wheathash.hpp"
#include "theme/ctintedsvgiconengine.h"
#include "utils/cexactsizeiconengine.h"


DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QVarLengthArray>
RESTORE_COMPILER_WARNINGS

#include <string>
#include <utility>

// Flat caps with a wholesale flush: telling the entries worth keeping from the rest would cost more than
// re-reading the few that get asked for again. 32k entries take under 2 MB; a large Windows icon is 256 KB.
static constexpr size_t maxCachedObjects = 32768;
// The OS's images and their copies at the sizes on screen. A full screen of icons must fit: QListView repaints every tile in the
// rect around the changed ones, so the icons a flush dropped would be requested again, and flushed again, without end.
// 64 px tiles with a different icon each, on a whole 4K screen at 100% scale, take about 230 MB.
static constexpr qsizetype maxCachedIconBytes = qsizetype{ 256 } * 1024 * 1024;

// The key a path's icon of this size is cached under.
// Windows: the path case-folded, and a folder's trailing separator dropped, so a path the shell reports matches the listing's.
[[nodiscard]] static uint64_t iconCacheKey(QStringView fullAbsolutePath, const IconSize size)
{
#ifdef _WIN32
	if (fullAbsolutePath.endsWith(u'/'))
		fullAbsolutePath.chop(1);

	QVarLengthArray<char16_t, 512> folded;
	folded.reserve(fullAbsolutePath.size());
	for (const QChar c : fullAbsolutePath)
		folded.push_back(c.toCaseFolded().unicode());

	return wheathash64v(size, QStringHash{}(QStringView{ folded.constData(), folded.size() }));
#else
	return wheathash64v(size, QStringHash{}(fullAbsolutePath));
#endif
}

// The size whose image is fetched: only Windows has a different image per size
[[nodiscard]] static constexpr IconSize fetchedSize([[maybe_unused]] const IconSize size) noexcept
{
#ifdef _WIN32
	return size;
#else
	return IconSize::Small;
#endif
}

[[nodiscard]] static QIcon paletteTextColouredGlyph(const FileGlyph glyph)
{
	return tintedSvgIcon(fileGlyphResource(glyph), [] { return QGuiApplication::palette().color(QPalette::Text); });
}

// Hashes the pixels, not the QImage: two icons that look alike must land on one cache entry. Row by row, because a
// scanline can carry padding that was never initialized.
[[nodiscard]] static uint64_t imageContentHash(const QImage& image) noexcept
{
	uint64_t hash = wheathash64v(static_cast<int>(image.format()));
	hash = wheathash64v(image.width(), hash);
	hash = wheathash64v(image.height(), hash);

	const auto bytesPerRow = static_cast<uint64_t>(image.width()) * static_cast<uint64_t>(image.depth() / 8);
	for (int y = 0, height = image.height(); y < height; ++y)
		hash = wheathash64(image.constScanLine(y), bytesPerRow, hash);

	return hash;
}

#ifndef _WIN32
// The pixels of a 16 px rendering: an icon of several resolutions has no single image to hash.
// Icons alike at that size share one stored icon.
[[nodiscard]] static uint64_t iconContentHash(const QIcon& icon)
{
	return imageContentHash(icon.pixmap(QSize{ 16, 16 }, 1.0).toImage());
}
#endif

template <typename Source>
CIconProvider::OsIcon CIconProvider::exactSizeIcon(Source source)
{
	auto* const engine = new CExactSizeIconEngine{ std::move(source), CExactSizeIconEngine::SmallSource::KeepSize };
	return { QIcon{ engine }, engine };
}

#ifdef _WIN32

#include "system/win_utils.hpp"
#include "threading/thread_helpers.h"

#include <Windows.h>

enum { DeliverIconsTag };

// Deep enough to hold several screens of backlog, shallow enough that a query stuck on an unreachable path isn't
// holding up much. Anything dropped is asked for again the next time its row is painted.
static constexpr size_t maxPendingRequests = 512;

#endif

CIconProvider::CIconProvider() :
	_folderGlyph{ paletteTextColouredGlyph(FileGlyph::Folder) },
	_fileGlyph{ paletteTextColouredGlyph(FileGlyph::File) },
	_provider{ std::make_unique<CIconProviderImpl>() }
{
	settingsChanged();
	watchForAppearanceChanges();

#ifdef _WIN32
	_wakeEvent = ::CreateEventW(nullptr, FALSE /* auto-reset */, FALSE, nullptr);
	assert_r(_wakeEvent);
	if (_wakeEvent)
		_retrievalThread = std::thread{ [this] { iconRetrievalThreadFunc(); } };
#endif
}

CIconProvider::~CIconProvider()
{
#ifdef _WIN32
	if (_retrievalThread.joinable())
	{
		_stopRequested = true;
		::SetEvent(_wakeEvent);
		// Waits out at most one query in flight, which an unreachable path can hold for as long as the shell's timeout.
		_retrievalThread.join();
	}

	if (_wakeEvent)
		::CloseHandle(_wakeEvent);
#endif
}

CIconProvider::FileIcon CIconProvider::genericIconFor(const CFileSystemObject& object, [[maybe_unused]] IconSize size)
{
	_iconsQueriedSinceLimitCheck = true;
	if (object.isDir())
		return FileGlyph::Folder;

#ifdef __APPLE__
	return FileGlyph::File;
#else
	size = fetchedSize(size);
	auto& typeIconByExtension = _typeIconByExtension[static_cast<size_t>(size)];
	const QStringView extension = object.extension();
	auto typeIcon = typeIconByExtension.find(extension);
	if (typeIcon == typeIconByExtension.end())
	{
		QString extensionString = extension.toString();
		std::optional<OsIcon> fetched = fetchTypeIcon(extensionString, size);
		if (!fetched)
			return FileGlyph::File; // not kept: the next query asks again

		typeIcon = typeIconByExtension.emplace(std::move(extensionString), std::move(*fetched)).first;
	}

	const QIcon& icon = typeIcon->second.icon;
	return icon.isNull() ? FileIcon{ FileGlyph::File } : FileIcon{ icon };
#endif
}

QIcon CIconProvider::qIcon(const FileIcon& icon) const
{
	if (const FileGlyph* const glyph = std::get_if<FileGlyph>(&icon))
		return *glyph == FileGlyph::Folder ? _folderGlyph : _fileGlyph;

	return std::get<QIcon>(icon);
}

#ifndef _WIN32
CIconProvider::CachedLookup CIconProvider::preciseLookupBlocking(const CFileSystemObject& object)
{
	const QString& fullAbsolutePath = object.fullAbsolutePath();
	if (fullAbsolutePath.isEmpty())
		return {};

	const uint64_t cacheKey = iconCacheKey(fullAbsolutePath, IconSize::Small);
	if (CachedLookup cached = cachedPreciseIcon(cacheKey, object.modificationTime()); !cached.icon.isNull() && !cached.stale)
		return cached;

	FetchedIcon fetched = fetchPreciseIcon(fullAbsolutePath);
	if (fetched.osIcon.icon.isNull())
		return {};

	CachedLookup lookup{ .icon = fetched.osIcon.icon, .contentHash = fetched.contentHash };
	cachePreciseIcon(cacheKey, object.hash(), object.modificationTime(), std::move(fetched));
	return lookup;
}
#endif

CIconProvider::FileIcon CIconProvider::bestAvailableIconFor(const CFileSystemObject& object, IconSize size)
{
	const QString& fullAbsolutePath = object.fullAbsolutePath();
	if (fullAbsolutePath.isEmpty())
		return QIcon{};

	_iconsQueriedSinceLimitCheck = true;
	size = fetchedSize(size);
#ifdef _WIN32
	const uint64_t cacheKey = iconCacheKey(fullAbsolutePath, size);
	const CachedLookup cached = cachedPreciseIcon(cacheKey, object.modificationTime());
	if (cached.icon.isNull() || cached.stale)
		requestPreciseIcon(fullAbsolutePath, cacheKey, object.hash(), object.modificationTime(), size);
#else
#ifndef __APPLE__
	if (!object.isDir())
		return genericIconFor(object); // a file's own icon is its MIME type's
#endif
	const CachedLookup cached = preciseLookupBlocking(object);
#endif

	if (cached.icon.isNull())
		return genericIconFor(object, size);

	return glyphInPlaceOfDefault(cached.icon, cached.contentHash, object.isDir(), size);
}

CIconProvider::FileIcon CIconProvider::glyphInPlaceOfDefault(const QIcon& icon, const uint64_t contentHash, const bool isDir, const IconSize size)
{
	if (defaultIconHash(isDir, size) != contentHash)
		return icon;

	return isDir ? FileGlyph::Folder : FileGlyph::File;
}

std::optional<uint64_t> CIconProvider::defaultIconHash(const bool isDir, const IconSize size)
{
	std::optional<uint64_t>& hash = (isDir ? _defaultFolderIconHash : _defaultFileIconHash)[static_cast<size_t>(size)];
	if (hash)
		return hash;

#ifdef _WIN32
	// No program claims this extension: the shell answers with its icon for an unknown type
	static const QString unclaimedExtension = QStringLiteral("filecommander-unclaimed-type");
	if (const QImage image = _provider->genericIconImage(isDir ? QString{} : unclaimedExtension, isDir, size); !image.isNull())
		hash = imageContentHash(image);
#else
	if (const QIcon icon = _provider->defaultIcon(isDir); !icon.isNull())
		hash = iconContentHash(icon);
#endif

	return hash;
}

void CIconProvider::addIconsChangedListener(IconsChangedListener* listener)
{
	_iconsChangedListeners.addSubscriber(listener);
}

void CIconProvider::removeIconsChangedListener(IconsChangedListener* listener)
{
	_iconsChangedListeners.removeSubscriber(listener);
}

void CIconProvider::uiThreadTimerTick()
{
	// Before the delivery below, so that a flush doesn't drop the icons it brings
	if (std::exchange(_iconsQueriedSinceLimitCheck, false))
		enforceCacheLimits();

	_uiThreadQueue.exec();
}

void CIconProvider::settingsChanged()
{
	_provider->setShowOverlayIcons(QSettings{}.value(KEY_INTERFACE_SHOW_SPECIAL_FOLDER_ICONS, false).toBool());
	invalidateCache();
}

void CIconProvider::invalidateCache()
{
	dropCachedIcons();
	_defaultFolderIconHash.fill(std::nullopt);
	_defaultFileIconHash.fill(std::nullopt);

#ifdef _WIN32
	++_requestGeneration;
	_requestedKeys.clear();

	{
		std::lock_guard locker{ _queueMutex };
		_pendingRequests.clear();
		_retrievedIcons.clear();
	}
#endif

	_iconsChangedListeners.invokeCallback(&IconsChangedListener::onAllIconsChanged);
}

void CIconProvider::markIconsStale(const std::span<const QString> fullAbsolutePaths)
{
	std::vector<qulonglong> changedObjects;
	for (const QString& path : fullAbsolutePaths)
	{
		for (const IconSize size : { IconSize::Small, IconSize::Large })
		{
			const auto cached = _cachedIconByPathKey.find(iconCacheKey(path, size));
			if (cached == _cachedIconByPathKey.end() || cached->second.stale)
				continue;

			cached->second.stale = true;
			changedObjects.push_back(cached->second.objectHash);
		}
	}

	if (!changedObjects.empty())
		_iconsChangedListeners.invokeCallback(&IconsChangedListener::onIconsChanged, changedObjects);
}

void CIconProvider::watchForAppearanceChanges()
{
	auto* application = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
	assert_and_return_r(application, );

	// The shell sizes its icons from the system small-icon metric, which follows the display scale, so a scale
	// change leaves every cached pixmap the wrong size. Watching all the screens rather than working out which one
	// the panels are on costs a needless refetch when an unrelated monitor is rescaled.
	const auto dropOnScaleChange = [this](QScreen* screen) {
		connect(screen, &QScreen::logicalDotsPerInchChanged, this, [this] { invalidateCache(); });
	};

	for (QScreen* screen : QGuiApplication::screens())
		dropOnScaleChange(screen);

	connect(application, &QGuiApplication::screenAdded, this, dropOnScaleChange);
	// The metric follows the primary screen, so it changes when a different screen becomes primary even though no
	// screen's own scale did.
	connect(application, &QGuiApplication::primaryScreenChanged, this, [this] { invalidateCache(); });
}

#ifndef __APPLE__
std::optional<CIconProvider::OsIcon> CIconProvider::fetchTypeIcon(const QString& extension, [[maybe_unused]] const IconSize size)
{
#ifdef _WIN32
	const QImage image = _provider->genericIconImage(extension, false, size);
	if (image.isNull())
		return {};

	return defaultIconHash(false, size) == imageContentHash(image) ? OsIcon{} : exactSizeIcon(image);
#else
	QIcon icon = _provider->typeIcon(extension);
	return icon.isNull() ? OsIcon{} : exactSizeIcon(std::move(icon));
#endif
}
#endif

#ifndef _WIN32
CIconProvider::FetchedIcon CIconProvider::fetchPreciseIcon(const QString& fullAbsolutePath) const
{
	QIcon icon = _provider->iconFor(fullAbsolutePath);
	if (icon.isNull())
		return {};

	const uint64_t contentHash = iconContentHash(icon);
	return { exactSizeIcon(std::move(icon)), contentHash };
}
#endif

CIconProvider::CachedLookup CIconProvider::cachedPreciseIcon(const uint64_t cacheKey, const time_t modificationTime) const
{
	const auto cached = _cachedIconByPathKey.find(cacheKey);
	if (cached == _cachedIconByPathKey.end() || cached->second.modificationTime != modificationTime)
		return {};

	const auto icon = _iconByContentHash.find(cached->second.contentHash);
	assert_and_return_r(icon != _iconByContentHash.end(), {}); // The two are only ever filled and cleared together
	return { icon->second.icon, cached->second.contentHash, cached->second.stale };
}

void CIconProvider::cachePreciseIcon(const uint64_t cacheKey, const qulonglong objectHash, const time_t modificationTime, FetchedIcon&& fetched)
{
	_cachedIconByPathKey.insert_or_assign(cacheKey, CachedIcon{ fetched.contentHash, objectHash, modificationTime });
	_iconByContentHash.try_emplace(fetched.contentHash, std::move(fetched.osIcon));
}

void CIconProvider::enforceCacheLimits()
{
	qsizetype bytes = 0;
	const auto addBytesOf = [&bytes](const auto& osIcons) {
		for (const auto& [key, osIcon] : osIcons)
			bytes += osIcon.engine ? osIcon.engine->heldImageBytes() : 0;
	};

	addBytesOf(_iconByContentHash);
#ifndef __APPLE__
	for (const auto& typeIconByExtension : _typeIconByExtension)
		addBytesOf(typeIconByExtension);
#endif

	if (_cachedIconByPathKey.size() > maxCachedObjects || bytes > maxCachedIconBytes) [[unlikely]]
		dropCachedIcons();
}

void CIconProvider::dropCachedIcons()
{
	// Both, always: a stored icon is only reachable through the index that names its content hash.
	_cachedIconByPathKey.clear();
	_iconByContentHash.clear();
#ifndef __APPLE__
	for (auto& typeIconByExtension : _typeIconByExtension)
		typeIconByExtension.clear();
#endif
}

#ifdef _WIN32

void CIconProvider::requestPreciseIcon(const QString& fullAbsolutePath, const uint64_t cacheKey, const qulonglong objectHash, const time_t modificationTime, const IconSize size)
{
	if (!_requestedKeys.insert(cacheKey).second)
		return; // Already queued or in flight; repainting the row must not queue it again

	{
		std::lock_guard locker{ _queueMutex };
		_pendingRequests.push_back(IconRequest{ fullAbsolutePath, cacheKey, objectHash, modificationTime, _requestGeneration, size });
		if (_pendingRequests.size() > maxPendingRequests)
		{
			// The oldest request is the one a scroll has most likely carried off screen already.
			_requestedKeys.erase(_pendingRequests.front().cacheKey);
			_pendingRequests.pop_front();
		}
	}

	::SetEvent(_wakeEvent);
}

std::optional<CIconProvider::IconRequest> CIconProvider::takeNextRequest()
{
	std::lock_guard locker{ _queueMutex };
	if (_pendingRequests.empty())
		return {};

	// Newest first: those are the rows on screen now, and a fast scroll's leftovers age out at the other end
	// instead of being served.
	IconRequest request = std::move(_pendingRequests.back());
	_pendingRequests.pop_back();
	return request;
}

void CIconProvider::waitForWork()
{
	DWORD signaledIndex = 0;
	// Not a condition variable: a COM call marshalled into this apartment while the thread idles has to be
	// serviced, and only a COM-aware wait does that. Flags 0 - dispatch what COM requires, nothing more.
	const HRESULT waitResult = ::CoWaitForMultipleHandles(0, INFINITE, 1, &_wakeEvent, &signaledIndex);
	if (FAILED(waitResult)) [[unlikely]]
	{
		// Retrying a wait that cannot succeed would spin a core. The thread gives up instead, and every icon comes
		// from genericIconFor from here on.
		assert_unconditional_r("CoWaitForMultipleHandles failed, stopping background icon retrieval");
		_stopRequested = true;
	}
}

void CIconProvider::iconRetrievalThreadFunc()
{
	setThreadName("Icon retrieval thread");
	// One apartment for the thread's lifetime: shell icon handlers are COM objects, and entering the apartment per
	// query would unload and reload their DLLs between icons.
	CO_INIT_HELPER(COINIT_APARTMENTTHREADED);

	while (!_stopRequested)
	{
		const std::optional<IconRequest> request = takeNextRequest();
		if (!request)
		{
			waitForWork();
			continue;
		}

		// Contained as the pool and the execution queue contain theirs: allocating an image can throw, and an
		// escape from a thread function terminates the process over one icon. The key stays in
		// _requestedKeys, so the row keeps its generic icon until the next settings change.
		try
		{
			QImage image = _provider->preciseIconImage(request->path, request->size);
			const uint64_t contentHash = image.isNull() ? 0 : imageContentHash(image);

			{
				std::lock_guard locker{ _queueMutex };
				_retrievedIcons.push_back(RetrievedIcon{ std::move(image), request->cacheKey, request->objectHash, request->modificationTime, contentHash, request->generation });
			}
		}
		catch (const std::exception& e)
		{
			assert_unconditional_r(std::string{ "Exception retrieving an icon: " } + e.what());
			continue;
		}

		// Tagged: a burst of retrievals between two UI ticks collapses into a single delivery.
		_uiThreadQueue.enqueue([this] { deliverRetrievedIcons(); }, DeliverIconsTag);
	}
}

void CIconProvider::deliverRetrievedIcons()
{
	std::vector<RetrievedIcon> retrieved;
	{
		std::lock_guard locker{ _queueMutex };
		retrieved.swap(_retrievedIcons);
	}

	std::vector<qulonglong> updatedObjects;
	updatedObjects.reserve(retrieved.size());

	for (RetrievedIcon& retrievedIcon : retrieved)
	{
		// Cleared only here, so an object whose retrieval failed is asked for again the next time its row is painted.
		_requestedKeys.erase(retrievedIcon.cacheKey);
		if (retrievedIcon.image.isNull() || retrievedIcon.generation != _requestGeneration)
			continue;

		// Stored against the modification time the request carried, not the object's current one: if the object
		// changed in the meantime, the next lookup finds the mismatch and asks again.
		cachePreciseIcon(retrievedIcon.cacheKey, retrievedIcon.objectHash, retrievedIcon.modificationTime, FetchedIcon{ exactSizeIcon(std::move(retrievedIcon.image)), retrievedIcon.contentHash });
		updatedObjects.push_back(retrievedIcon.objectHash);
	}

	if (!updatedObjects.empty())
		_iconsChangedListeners.invokeCallback(&IconsChangedListener::onIconsChanged, updatedObjects);
}

#endif
