#pragma once

#include "cfilesystemobject.h"
#include "filesearchengine/cfilesearchengine.h"
#include "filesearchengine/filesearchquery.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "threading/cinterruptablethread.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <mutex>
#include <optional>
#include <span>
#include <stdint.h>
#include <vector>

class CFileContentComparer;

// Files with identical contents, at least two. Each is a separate file on disk: deleting one leaves the others.
// The exception is a file on a filesystem that gives files no identity: two paths to it, from different search roots, look like two files.
struct DuplicateSet
{
	std::vector<CFileSystemObject> files;

	[[nodiscard]] uint64_t fileSize() const { return files.front().size(); }
	// By deleting all files but one. An upper bound: deleting a file that has other hard links frees nothing.
	[[nodiscard]] uint64_t bytesToFree() const { return fileSize() * (files.size() - 1); }
};

// Finds the files that match a query and have identical contents, for a UI that polls it.
// A search lists the files, then those of the same size are compared, the largest first.
// - Empty files are ignored.
// - A symbolic link to a file is ignored: deleting it frees nothing.
// - Of several paths to one file (its hard links, or paths through folder links), a set lists only one.
// - A file whose contents are not on this machine (an online-only cloud file) is skipped: reading it would download it.
// - Alternate data streams are not compared.
class CDuplicateFinder final : private CFileSearchEngine::FileSearchListener
{
public:
	enum class Status {
		Finished,
		Cancelled,
		Failed // By an exception while comparing, such as running out of memory
	};

	struct Completion
	{
		Status status = Status::Failed;
		uint64_t filesFound = 0; // The paths found, without the ignored files
		// Counted only among the files that share their size with another one: no other file is read
		uint64_t onlineOnlyFiles = 0;
		uint64_t unreadableFiles = 0;
		uint64_t msElapsed = 0;
	};

	struct Batch
	{
		std::vector<DuplicateSet> sets; // The ones found since the previous batch
		QString currentPath; // The item last listed or compared
		std::optional<int> percentCompared; // Nullopt until all files are listed
		std::optional<Completion> completion; // Returned once, with the last sets
	};

	// Starts the search. Requires a query with roots and without contents; its item type is ignored.
	explicit CDuplicateFinder(FileSearchQuery query);
	~CDuplicateFinder() override; // Cancels and waits

	// The sets found so far stay available
	void cancel() noexcept;

	[[nodiscard]] Batch take();

private:
	struct Candidate
	{
		CFileSystemObject file;
		bool reachedThroughLink;
	};

	void itemScanned(const QString& currentItem) override;
	void matchFound(const CFileSystemObject& item, bool reachedThroughLink) override;
	void searchFinished(CFileSearchEngine::SearchStatus status, uint64_t itemsScanned, uint64_t inconclusiveItems, uint64_t msElapsed) override;

	// Below: called on _thread. The ones that return bool return false if cancelled.

	void run(const std::atomic<bool>& cancelled);
	[[nodiscard]] bool compareCandidates(const std::atomic<bool>& cancelled);
	[[nodiscard]] bool compareFilesOfSameSize(std::span<Candidate> candidates, CFileContentComparer& comparer, const std::atomic<bool>& cancelled);
	// Without the files that can't be compared and the repeated paths to one file
	[[nodiscard]] std::vector<CFileSystemObject> separateReadableFiles(std::span<Candidate> candidates, const std::atomic<bool>& cancelled);
	// The files that have the same bytes at the offset, in groups of two or more
	[[nodiscard]] std::vector<std::vector<CFileSystemObject>> splitBySample(std::vector<CFileSystemObject> files, uint64_t offset, const std::atomic<bool>& cancelled);
	// Moves the sets it finds to _pending
	[[nodiscard]] bool findIdenticalFiles(std::vector<CFileSystemObject> files, CFileContentComparer& comparer, const std::atomic<bool>& cancelled);

	void setCurrentPath(const QString& path);
	void setWorkDone(uint64_t workDone); // No further than _groupWorkEnd

private:
	// Written by the search until it ends, then used by _thread
	std::vector<Candidate> _candidates;

	// Used by _thread only
	Completion _summary;
	// See workFor(). _groupWorkEnd: the work done once the current group of same-size files is compared
	uint64_t _workDone = 0, _groupWorkEnd = 0, _totalWork = 0;

	std::mutex _mutex;
	Batch _pending; // Guarded by _mutex

	CFileSearchEngine _engine;
	// Last: destroyed first, joining the thread before the members it uses are gone
	CInterruptableThread _thread{ "Duplicate finder" };
};
