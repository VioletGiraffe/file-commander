#include "cduplicatefinder.h"

#include "filesystemhelpers/entryidentityhash.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "file.hpp" // thin_io
#include "foldercomparison/filecontentcomparison.h"
#include "fs.hpp" // thin_io
#include "hash/hash_functors.hpp"
#include "hash/rapidhash.hpp"
#include "qt_paths.hpp" // thin_io
#include "timing/ctimeelapsed.h"
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <iterator>
#include <utility>

static constexpr uint64_t sampleSize = 64 * 1024;
// An estimate for the progress: opening a file, to query it or to read a sample, takes about as long as reading this much more of it
static constexpr uint64_t workPerOpening = 256 * 1024;
static constexpr uint64_t openingsPerFile = 4; // One query and up to three samples

[[nodiscard]] static uint64_t workFor(const uint64_t fileSize, const size_t fileCount)
{
	return (fileSize + workPerOpening * openingsPerFile) * fileCount;
}

// Nullopt if the file could not be read
[[nodiscard]] static std::optional<uint64_t> sampleHash(const QString& path, const uint64_t offset)
{
	thin_io::file file;
	if (!file.open(thin_io::native_path(path).data(), thin_io::file::access_mode::Read))
		return std::nullopt;

	std::array<std::byte, sampleSize> sample;
	size_t length = 0;
	while (length < sample.size())
	{
		const auto bytesRead = file.pread(sample.data() + length, sample.size() - length, offset + length);
		if (!bytesRead)
			return std::nullopt;
		if (*bytesRead == 0)
			break; // The end of the file

		length += static_cast<size_t>(*bytesRead);
	}

	return rapidhash64(sample.data(), length);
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
	std::vector<Candidate> candidates = std::exchange(_candidates, {}); // Freed at the end: the finder can outlive the comparison by long
	std::ranges::stable_sort(candidates, std::greater{}, [](const Candidate& candidate) { return candidate.file.size(); });

	std::vector<std::span<Candidate>> groups; // Of the same size
	for (auto first = candidates.begin(); first != candidates.end(); )
	{
		const auto last = std::find_if(first, candidates.end(), [size = first->file.size()](const Candidate& candidate) { return candidate.file.size() != size; });
		if (last - first > 1)
		{
			groups.emplace_back(first, last);
			_totalWork += workFor(first->file.size(), groups.back().size());
		}
		first = last;
	}

	setWorkDone(0);
	if (groups.empty())
		return true;

	CFileContentComparer comparer;
	for (const auto& group : groups)
	{
		_groupWorkEnd += workFor(group.front().file.size(), group.size());
		if (!compareFilesOfSameSize(group, comparer, cancelled))
			return false;
		setWorkDone(_groupWorkEnd);
	}

	return true;
}

bool CDuplicateFinder::compareFilesOfSameSize(const std::span<Candidate> candidates, CFileContentComparer& comparer, const std::atomic<bool>& cancelled)
{
	const uint64_t fileSize = candidates.front().file.size();

	std::vector<std::vector<CFileSystemObject>> groups;
	groups.push_back(separateReadableFiles(candidates, cancelled));

	// Files of one format often start alike, so the start alone can leave many different files together.
	// Those would be compared each with each.
	std::vector<uint64_t> sampleOffsets{ 0 };
	if (fileSize > sampleSize)
		sampleOffsets.insert(sampleOffsets.end(), { fileSize / 2, fileSize - sampleSize });

	for (const uint64_t offset : sampleOffsets)
	{
		std::vector<std::vector<CFileSystemObject>> smallerGroups;
		for (auto& group : groups)
		{
			if (group.size() > 1)
				std::ranges::move(splitBySample(std::move(group), offset, cancelled), std::back_inserter(smallerGroups));
		}
		groups = std::move(smallerGroups);
	}

	for (auto& group : groups)
	{
		if (!findIdenticalFiles(std::move(group), comparer, cancelled))
			return false;
	}

	return !cancelled;
}

std::vector<CFileSystemObject> CDuplicateFinder::separateReadableFiles(const std::span<Candidate> candidates, const std::atomic<bool>& cancelled)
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

std::vector<std::vector<CFileSystemObject>> CDuplicateFinder::splitBySample(std::vector<CFileSystemObject> files, const uint64_t offset, const std::atomic<bool>& cancelled)
{
	std::vector<std::vector<CFileSystemObject>> groups;
	ankerl::unordered_dense::map<uint64_t, size_t, identity_hash> groupIndexByHash;
	for (CFileSystemObject& file : files)
	{
		if (cancelled)
			return {};

		setCurrentPath(file.fullAbsolutePath());
		setWorkDone(_workDone + workPerOpening);

		const auto hash = sampleHash(file.fullAbsolutePath(), offset);
		if (!hash)
		{
			++_summary.unreadableFiles;
			continue;
		}

		const auto [it, isNew] = groupIndexByHash.try_emplace(*hash, groups.size());
		if (isNew)
			groups.emplace_back();
		groups[it->second].push_back(std::move(file));
	}

	std::erase_if(groups, [](const auto& group) { return group.size() < 2; });
	return groups;
}

bool CDuplicateFinder::findIdenticalFiles(std::vector<CFileSystemObject> files, CFileContentComparer& comparer, const std::atomic<bool>& cancelled)
{
	// Each round compares the first file with all the others, and leaves the different ones for the next round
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
			return false;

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
		files = std::move(differentFiles);
	}

	return true;
}

void CDuplicateFinder::setCurrentPath(const QString& path)
{
	std::lock_guard lock{ _mutex };
	_pending.currentPath = path;
}

void CDuplicateFinder::setWorkDone(const uint64_t workDone)
{
	_workDone = std::min(workDone, _groupWorkEnd); // A file compared in several rounds would exceed its share
	const int percent = _totalWork > 0 ? static_cast<int>(_workDone * 100 / _totalWork) : 100;
	std::lock_guard lock{ _mutex };
	_pending.percentCompared = percent;
}
