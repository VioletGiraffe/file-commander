#pragma once

#include "foldersummary.h"

#include <memory>
#include <stddef.h>
#include <stdint.h>
#include <vector>

class CThreadPool;

// Calculates the sizes of folders on a pool. The constructor starts it; the owner polls it.
class CFolderSizeScan
{
public:
	// pool must outlive the tasks that the scan queues on it
	CFolderSizeScan(std::vector<QString> folders, CThreadPool& pool);
	// Cancels the scan and returns at once: the pool's threads stop after the folders they are listing
	~CFolderSizeScan();
	// Returns once the scan has no folder open, which takes as long as the listings in progress. Does not wait for the scan's turn on the pool.
	void cancelAndWait();

	CFolderSizeScan(const CFolderSizeScan&) = delete;
	CFolderSizeScan& operator=(const CFolderSizeScan&) = delete;

	[[nodiscard]] bool finished() const;
	// False for a scan that was cancelled or failed
	[[nodiscard]] bool complete() const;
	// Of the folders, in their order. Final if complete() was already true before the call.
	[[nodiscard]] std::vector<uint64_t> sizesSoFar() const;

private:
	struct State;
	std::shared_ptr<State> _state; // Shared with the pool's task
};

// At most maxCount of the source's files and subfolders, largest first.
// subfolderSizes: in the order of source.subfolders
[[nodiscard]] std::vector<SizedItem> largestItems(const FolderSizesSource& source, const std::vector<uint64_t>& subfolderSizes, size_t maxCount);
