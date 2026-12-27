#include "foldersizes.h"

#include "filesystemhelpers/filestatistics.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "threading/cthreadpool.h"
#include "utility/on_scope_exit.hpp"


#include <algorithm>
#include <atomic>
#include <functional>
#include <iterator>
#include <numeric>
#include <utility>

struct CFolderSizeScan::State
{
	enum class Progress { Queued, Running, Incomplete, Complete }; // The last two: finished

	explicit State(std::vector<QString> foldersToScan) : folders{ std::move(foldersToScan) }, sizes(folders.size()) {}

	const std::vector<QString> folders;
	std::vector<std::atomic<uint64_t>> sizes;
	std::atomic_bool cancelled{ false };
	std::atomic<Progress> progress{ Progress::Queued };
};

CFolderSizeScan::CFolderSizeScan(std::vector<QString> folders, CThreadPool& pool) :
	_state{ std::make_shared<State>(std::move(folders)) }
{
	pool.enqueue([state = _state, &pool] {
		using enum State::Progress;
		State::Progress result = Incomplete;
		// Also on a throw, which the pool contains: the owner waits for this
		EXEC_ON_SCOPE_EXIT([&state, &result] {
			state->progress = result;
			state->progress.notify_all();
		});

		// Before reading `cancelled`: cancelAndWait() sets `cancelled` and then reads `progress`, so either this task sees the
		// cancellation, or cancelAndWait() sees that the task is running and waits.
		state->progress = Running;
		if (state->cancelled)
			return;

		(void)calculateStatsFor(state->folders, pool, 0, state->cancelled, {}, state->sizes);
		if (!state->cancelled)
			result = Complete;
	});
}

CFolderSizeScan::~CFolderSizeScan()
{
	_state->cancelled = true;
}

void CFolderSizeScan::cancelAndWait()
{
	_state->cancelled = true;
	_state->progress.wait(State::Progress::Running);
}

bool CFolderSizeScan::finished() const
{
	const State::Progress progress = _state->progress;
	return progress == State::Progress::Incomplete || progress == State::Progress::Complete;
}

bool CFolderSizeScan::complete() const
{
	return _state->progress == State::Progress::Complete;
}

std::vector<uint64_t> CFolderSizeScan::sizesSoFar() const
{
	std::vector<uint64_t> sizes;
	sizes.reserve(_state->sizes.size());
	for (const std::atomic<uint64_t>& size : _state->sizes)
		sizes.push_back(size.load(std::memory_order_relaxed));
	return sizes;
}

std::vector<SizedItem> largestItems(const FolderSizesSource& source, const std::vector<uint64_t>& subfolderSizes, const size_t maxCount)
{
	assert_and_return_r(subfolderSizes.size() == source.subfolders.size(), {});

	std::vector<size_t> indices(subfolderSizes.size());
	std::iota(indices.begin(), indices.end(), size_t{ 0 });
	const auto end = indices.begin() + static_cast<ptrdiff_t>(std::min(maxCount, indices.size()));
	std::partial_sort(indices.begin(), end, indices.end(), [&subfolderSizes](const size_t l, const size_t r) {
		// Equal ones keep the listing's order, so that rows don't swap places while a scan runs
		return subfolderSizes[l] != subfolderSizes[r] ? subfolderSizes[l] > subfolderSizes[r] : l < r;
	});

	std::vector<SizedItem> folders;
	std::transform(indices.begin(), end, std::back_inserter(folders), [&](const size_t index) {
		return SizedItem{ .name = source.subfolders[index], .size = subfolderSizes[index], .isFolder = true };
	});

	std::vector<SizedItem> items;
	std::ranges::merge(folders, source.largestFiles, std::back_inserter(items), std::greater{}, &SizedItem::size, &SizedItem::size);
	if (items.size() > maxCount)
		items.resize(maxCount);
	return items;
}
