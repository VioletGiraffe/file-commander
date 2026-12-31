#pragma once

#include "cfilesystemobject.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "threading/cbackgroundtask.h"


DISABLE_COMPILER_WARNINGS
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <optional>
#include <vector>

// Identical files, as a search found them
struct DuplicatesToDelete
{
	std::vector<CFileSystemObject> filesToKeep;
	std::vector<CFileSystemObject> filesToDelete;
};

// Checks that deleting duplicates still leaves a copy of each: files may have changed since the search.
// A file passes if all of this is true:
// - It has the size and the modification time it had when it was found, and so does at least one file to keep.
// - It is not the same file on disk as one of these files to keep. On a filesystem that gives files no identity, that is unknown and no file passes.
// Runs on a CBackgroundTask, which the constructor starts, for a UI that polls it.
class CDuplicateDeletionCheck
{
public:
	struct Result
	{
		QStringList safePaths;
		QStringList skippedPaths; // The files to delete that didn't pass
	};

	explicit CDuplicateDeletionCheck(std::vector<DuplicatesToDelete> sets);

	[[nodiscard]] int percent() const noexcept { return _percent; }
	[[nodiscard]] bool finished() { return _task.finished(); }
	// Requires finished(). Empty if cancelled or failed.
	[[nodiscard]] const std::optional<Result>& result() const noexcept { return _task.result(); }

private:
	std::atomic<int> _percent{ 0 };
	// Last: destroyed first, joining the check before the field it writes is gone
	CBackgroundTask<Result> _task{ "Duplicate deletion check" };
};
