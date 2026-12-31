#include "cduplicatefinder.h"

#include "filesystemhelpers/entryidentityhash.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "foldercomparison/filecontentcomparison.h"
#include "fs.hpp" // thin_io
#include "hash/rapidhash.hpp"
#include "qt_paths.hpp" // thin_io
#include "qtcore_helpers/displayformatting.hpp"
#include "timing/ctimeelapsed.h"
#include "uncached_io.hpp" // thin_io
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <QObject>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <ranges>
#include <span>
#include <utility>

static constexpr uint64_t sampleSize = 64 * 1024;
static constexpr uint64_t blockSize = 8 * 1024 * 1024;
// An estimate for the progress: opening a file, to query it or to read a part of it, takes about as long as reading this much more of it
static constexpr uint64_t workPerOpening = 256 * 1024;
static constexpr uint64_t openingsPerFile = 4; // One query and up to three samples

[[nodiscard]] static uint64_t workFor(const uint64_t fileSize, const size_t fileCount)
{
	return (fileSize + workPerOpening * openingsPerFile) * fileCount;
}

// The hash of 'length' bytes at the offset, or fewer if the file ends before. Nullopt if the file could not be read.
// Requires a buffer of at least 'length' bytes. NoOsCaching also requires the offset, the buffer and its size to be aligned: see uncached_io.hpp.
[[nodiscard]] static std::optional<uint64_t> contentHash(const QString& path, const uint64_t offset, const size_t length, const std::span<std::byte> buffer,
	const thin_io::file::sys_cache_mode cacheMode)
{
	thin_io::file file;
	if (!file.open(thin_io::native_path(path).data(), thin_io::file::access_mode::Read, cacheMode))
		return std::nullopt;

	size_t totalRead = 0;
	while (totalRead < length)
	{
		// Requests a full buffer even when 'length' is smaller: uncached reads need an aligned size
		const auto bytesRead = file.pread(buffer.data() + totalRead, buffer.size() - totalRead, offset + totalRead);
		if (!bytesRead)
			return std::nullopt;
		if (*bytesRead == 0)
			break; // The end of the file

		totalRead += static_cast<size_t>(*bytesRead);
	}

	return rapidhash64(buffer.data(), std::min(totalRead, length));
}

// Groups of two or more items with the same key, in ascending order of the keys. The items of a group keep their order.
// keyOf returns uint64_t, or std::optional<uint64_t>: the items without a key are dropped.
template <typename Item, typename KeyOf>
[[nodiscard]] static std::vector<std::vector<Item>> groupsWithSameKey(std::vector<Item> items, const KeyOf& keyOf)
{
	std::map<uint64_t, std::vector<Item>> itemsByKey;
	for (Item& item : items)
	{
		if (const std::optional<uint64_t> key = keyOf(item))
			itemsByKey[*key].push_back(std::move(item));
	}

	std::vector<std::vector<Item>> groups;
	for (auto& [key, group] : itemsByKey)
	{
		if (group.size() > 1)
			groups.push_back(std::move(group));
	}
	return groups;
}

CDuplicateFinder::CDuplicateFinder(FileSearchQuery query)
{
	assert_r(query.contents.isEmpty()); // A search by contents reports its matches on several threads at once
	query.itemType = FileSearchQuery::ItemType::Files;

	const bool searchStarted = _engine.search(query, this);
	assert_r(searchStarted);
	_thread.start([this](const std::atomic<bool>& cancelled) { run(cancelled); });
}

CDuplicateFinder::~CDuplicateFinder()
{
	cancel();
}

void CDuplicateFinder::cancel() noexcept
{
	// In this order: when the search ends early, run() must find the flag set
	_thread.requestCancellation();
	_engine.stopSearching();
}

CDuplicateFinder::Batch CDuplicateFinder::take()
{
	std::lock_guard lock{ _mutex };
	Batch batch{ .currentPath = _pending.currentPath, .percentCompared = _pending.percentCompared };
	batch.sets.swap(_pending.sets);
	batch.completion.swap(_pending.completion);
	return batch;
}

void CDuplicateFinder::itemScanned(const QString& currentItem)
{
	setCurrentPath(currentItem);
}

void CDuplicateFinder::matchFound(const CFileSystemObject& item, const bool reachedThroughLink)
{
	// A macOS bundle matches as a file, but is a folder
	if (item.isFile() && !item.isLink() && item.size() > 0)
		_candidates.push_back({ item, reachedThroughLink });
}

void CDuplicateFinder::searchFinished(CFileSearchEngine::SearchStatus, uint64_t, uint64_t, uint64_t)
{
}

void CDuplicateFinder::run(const std::atomic<bool>& cancelled)
{
	const CTimeElapsed timer{ true };
	// Also on an exception, which the thread only logs: the owner waits for the completion
	EXEC_ON_SCOPE_EXIT([&] {
		_summary.msElapsed = timer.elapsed();
		std::lock_guard lock{ _mutex };
		_pending.completion = _summary;
	});

	_engine.waitForSearchToFinish();
	_summary.filesFound = _candidates.size();
	_summary.status = !cancelled && compareCandidates(cancelled) ? Status::Finished : Status::Cancelled;
}

bool CDuplicateFinder::compareCandidates(const std::atomic<bool>& cancelled)
{
	auto groups = groupsWithSameKey(std::exchange(_candidates, {}), [](const Candidate& candidate) { return candidate.file.size(); });
	for (const auto& group : groups)
		_totalWork += workFor(group.front().file.size(), group.size());

	setWorkDone(0);
	if (groups.empty())
		return true;

	CFileContentComparer comparer;
	for (auto& group : groups | std::views::reverse) // The largest files first
	{
		_groupWorkEnd += workFor(group.front().file.size(), group.size());
		if (!compareFilesOfSameSize(std::move(group), comparer, cancelled))
			return false;
		setWorkDone(_groupWorkEnd);
	}

	return true;
}

bool CDuplicateFinder::compareFilesOfSameSize(std::vector<Candidate> candidates, CFileContentComparer& comparer, const std::atomic<bool>& cancelled)
{
	const uint64_t fileSize = candidates.front().file.size();

	std::vector<std::vector<CFileSystemObject>> groups;
	groups.push_back(separateReadableFiles(std::move(candidates), cancelled));

	// Files of one format often start alike, so the start alone can leave many different files together
	std::vector<uint64_t> sampleOffsets{ 0 };
	if (fileSize > sampleSize)
		sampleOffsets.insert(sampleOffsets.end(), { fileSize / 2, fileSize - sampleSize });

	std::vector<std::byte> sampleBuffer(sampleSize);
	for (const uint64_t offset : sampleOffsets)
	{
		std::vector<std::vector<CFileSystemObject>> smallerGroups;
		for (auto& group : groups)
		{
			if (group.size() > 1)
				std::ranges::move(splitByContent(std::move(group), offset, sampleBuffer, CacheMode::CachingEnabled, cancelled), std::back_inserter(smallerGroups));
		}
		groups = std::move(smallerGroups);
	}

	for (auto& group : groups)
	{
		// Most groups end here: their files are all identical
		auto differentFiles = extractFilesIdenticalToFirst(std::move(group), comparer, cancelled);
		if (differentFiles.size() > 1)
			findIdenticalFilesByBlocks(std::move(differentFiles), fileSize, comparer, cancelled);
	}

	return !cancelled;
}

std::vector<CFileSystemObject> CDuplicateFinder::separateReadableFiles(std::vector<Candidate> candidates, const std::atomic<bool>& cancelled)
{
	// Of several paths to one file, the first is kept: preferably the file's own
	std::ranges::stable_partition(candidates, std::logical_not{}, &Candidate::reachedThroughLink);

	std::vector<CFileSystemObject> files;
	EntryIdentitySet identities;
	for (Candidate& candidate : candidates)
	{
		if (cancelled)
			break;

		setCurrentPath(candidate.file.fullAbsolutePath());
		setWorkDone(_workDone + workPerOpening);

		const auto metadata = thin_io::get_entry_metadata(thin_io::native_path(candidate.file.fullAbsolutePath()).data(), thin_io::link_behavior::follow);
		if (!metadata)
		{
			++_summary.unreadableFiles;
			continue;
		}

		// Without an identity, a file found through a link can be one already listed under its own path
		const bool isRepeated = metadata->identity ? !identities.insert(*metadata->identity).second : candidate.reachedThroughLink;
		if (isRepeated)
			continue;

		if (metadata->attributes.contents_not_local)
			++_summary.onlineOnlyFiles;
		else
			files.push_back(std::move(candidate.file));
	}

	return files;
}

std::vector<std::vector<CFileSystemObject>> CDuplicateFinder::splitByContent(std::vector<CFileSystemObject> files, const uint64_t offset, const std::span<std::byte> buffer,
	const CacheMode cacheMode, const std::atomic<bool>& cancelled)
{
	return groupsWithSameKey(std::move(files), [&](const CFileSystemObject& file) -> std::optional<uint64_t> {
		if (cancelled)
			return std::nullopt;

		const auto length = static_cast<size_t>(std::min<uint64_t>(buffer.size(), file.size() - offset));
		setCurrentPath(file.fullAbsolutePath());
		setWorkDone(_workDone + workPerOpening + length);

		auto hash = contentHash(file.fullAbsolutePath(), offset, length, buffer, cacheMode);
		if (!hash && cacheMode == CacheMode::NoOsCaching) // Some filesystems refuse uncached reads
			hash = contentHash(file.fullAbsolutePath(), offset, length, buffer, CacheMode::CachingEnabled);
		if (!hash)
			++_summary.unreadableFiles;
		return hash;
	});
}

void CDuplicateFinder::findIdenticalFilesByBlocks(std::vector<CFileSystemObject> files, const uint64_t fileSize, CFileContentComparer& comparer, const std::atomic<bool>& cancelled)
{
	struct Group
	{
		std::vector<CFileSystemObject> files; // Their hashes of every block before nextOffset are equal
		uint64_t nextOffset;
	};
	std::vector<Group> groups;
	groups.push_back({ std::move(files), 0 });

	const auto bufferSize = static_cast<size_t>(thin_io::uncached_io_size(std::min(blockSize, fileSize)));
	const auto buffer = thin_io::make_uncached_io_buffer(bufferSize);
	while (!groups.empty())
	{
		Group group = std::move(groups.back());
		groups.pop_back();

		if (group.nextOffset < fileSize)
		{
			for (auto& smallerGroup : splitByContent(std::move(group.files), group.nextOffset, { buffer.get(), bufferSize }, CacheMode::NoOsCaching, cancelled))
				groups.push_back({ std::move(smallerGroup), group.nextOffset + blockSize });
			continue;
		}

		// Repeats only if different blocks had the same hash, or a file has changed since it was hashed
		while (group.files.size() > 1)
			group.files = extractFilesIdenticalToFirst(std::move(group.files), comparer, cancelled);
	}
}

std::vector<CFileSystemObject> CDuplicateFinder::extractFilesIdenticalToFirst(std::vector<CFileSystemObject> files, CFileContentComparer& comparer, const std::atomic<bool>& cancelled)
{
	// Repeats only if the first file could not be read
	while (files.size() > 1)
	{
		const QString referencePath = files.front().fullAbsolutePath();
		setCurrentPath(referencePath);

		std::vector<QString> otherPaths;
		otherPaths.reserve(files.size() - 1);
		for (size_t i = 1; i < files.size(); ++i)
			otherPaths.push_back(files[i].fullAbsolutePath());

		const auto results = comparer.compareContentsWithEach(referencePath, otherPaths, cancelled, [this](const uint64_t bytesCompared) { setWorkDone(_workDone + bytesCompared); });
		if (cancelled)
			break;

		if (!results)
		{
			++_summary.unreadableFiles;
			files.erase(files.begin());
			continue;
		}

		DuplicateSet set;
		set.files.push_back(std::move(files.front()));
		std::vector<CFileSystemObject> differentFiles;
		for (size_t i = 0; i < results->size(); ++i)
		{
			CFileSystemObject& file = files[i + 1];
			if ((*results)[i] == ContentComparisonResult::Equal)
				set.files.push_back(std::move(file));
			else if ((*results)[i] == ContentComparisonResult::Different)
				differentFiles.push_back(std::move(file));
			else
				++_summary.unreadableFiles;
		}

		if (set.files.size() > 1)
		{
			std::lock_guard lock{ _mutex };
			_pending.sets.push_back(std::move(set));
		}
		return differentFiles;
	}

	return {};
}

void CDuplicateFinder::setCurrentPath(const QString& path)
{
	std::lock_guard lock{ _mutex };
	_pending.currentPath = path;
}

void CDuplicateFinder::setWorkDone(const uint64_t workDone)
{
	_workDone = std::min(workDone, _groupWorkEnd); // A file both hashed by blocks and compared would exceed its share
	const int percent = _totalWork > 0 ? static_cast<int>(_workDone * 100 / _totalWork) : 100;
	std::lock_guard lock{ _mutex };
	_pending.percentCompared = percent;
}

QString duplicateSearchCompletionText(const CDuplicateFinder::Completion& completion, const DuplicateTotals& found)
{
	QStringList sentences;
	if (completion.status == CDuplicateFinder::Status::Cancelled)
		sentences.push_back(QObject::tr("Stopped before the end."));
	else if (completion.status == CDuplicateFinder::Status::Failed)
		sentences.push_back(QObject::tr("The search failed before the end."));

	if (found.sets == 0)
		sentences.push_back(QObject::tr("No duplicates found."));
	else
	{
		const QString setsText = found.sets == 1 ? QObject::tr("1 set of duplicates") : QObject::tr("%1 sets of duplicates").arg(found.sets);
		sentences.push_back(QObject::tr("%1, %2 files: up to %3 can be freed.").arg(setsText, QString::number(found.files), fileSizeToString(found.bytesToFree)));
	}

	// Without these, the results would look complete
	if (completion.onlineOnlyFiles > 0)
		sentences.push_back(QObject::tr("Online-only files skipped: %1.").arg(completion.onlineOnlyFiles));
	if (completion.unreadableFiles > 0)
		sentences.push_back(QObject::tr("Files that could not be read: %1.").arg(completion.unreadableFiles));

	sentences.push_back(QObject::tr("Files searched: %1 in %2 s.").arg(QString::number(completion.filesFound), QString::number(static_cast<double>(completion.msElapsed) * 1e-3, 'f', 1)));
	return sentences.join(' ');
}
