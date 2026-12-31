#pragma once

#include "cduplicatefinder.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <stddef.h>
#include <stdint.h>
#include <vector>

// A set of identical files, some of them marked for deletion. At least one file always stays unmarked.
class CMarkedDuplicateSet
{
public:
	explicit CMarkedDuplicateSet(DuplicateSet set);

	[[nodiscard]] const DuplicateSet& set() const noexcept { return _set; }
	[[nodiscard]] bool isMarked(size_t fileIndex) const { return _marked[fileIndex]; }
	[[nodiscard]] size_t markedCount() const noexcept { return _markedCount; }

	// Returns false and changes nothing if no file would stay unmarked
	[[nodiscard]] bool setMarked(size_t fileIndex, bool marked);

	// Both replace the marks. Of equally old files, the first one stays unmarked.
	void markAllButNewest();
	void markAllButOldest();
	void unmarkAll();
	// Adds marks to the files in the folder and below it. Does nothing if no file outside of it is unmarked.
	// folderPath is absolute and ends with '/'
	void markFilesInFolder(const QString& folderPath);

	// For files that are gone
	void removeFiles(const std::function<bool (const CFileSystemObject& file)>& isRemoved);

private:
	void markAllBut(size_t fileIndex);

private:
	DuplicateSet _set;
	std::vector<bool> _marked; // Parallel to _set.files
	size_t _markedCount = 0;
};
