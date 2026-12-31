#include "cduplicatedeletioncheck.h"

// Submodule includes
#include "directoryscan/thinioqstring.h"
#include "fs.hpp" // thin_io
#include "qt_paths.hpp" // thin_io


#include <algorithm>
#include <stddef.h>
#include <utility>

// The identity of the file on disk. Nullopt if it has changed since it was listed, or has no identity.
[[nodiscard]] static std::optional<thin_io::entry_identity> identityIfUnchanged(const CFileSystemObject& listedFile)
{
	// Not a new CFileSystemObject: on Windows, its size and time can be outdated
	const QString& path = listedFile.fullAbsolutePath();
	const auto status = thin_io::get_entry_status(thin_io::native_path(path).data(), thin_io::link_behavior::do_not_follow);
	if (!status || status->attributes.is_link || status->attributes.kind != thin_io::entry_kind::regular_file
		|| status->logical_size != listedFile.size() || static_cast<time_t>(status->times.last_write.seconds) != listedFile.modificationTime())
	{
		return std::nullopt;
	}

	return resolvedObjectId(path);
}

CDuplicateDeletionCheck::CDuplicateDeletionCheck(std::vector<DuplicatesToDelete> sets)
{
	_task.start([this, sets{ std::move(sets) }](const std::atomic<bool>& cancelled) -> std::optional<Result> {
		size_t fileCount = 0, filesChecked = 0;
		for (const DuplicatesToDelete& set : sets)
			fileCount += set.filesToKeep.size() + set.filesToDelete.size();
		const auto countCheckedFile = [&] { _percent = static_cast<int>(++filesChecked * 100 / fileCount); };

		Result result;
		for (const DuplicatesToDelete& set : sets)
		{
			std::vector<thin_io::entry_identity> keptIdentities;
			for (const CFileSystemObject& file : set.filesToKeep)
			{
				if (cancelled)
					return std::nullopt;

				if (const auto identity = identityIfUnchanged(file))
					keptIdentities.push_back(*identity);
				countCheckedFile();
			}

			for (const CFileSystemObject& file : set.filesToDelete)
			{
				if (cancelled)
					return std::nullopt;

				const auto identity = identityIfUnchanged(file);
				const bool isSafe = identity && !keptIdentities.empty() && std::ranges::find(keptIdentities, *identity) == keptIdentities.end();
				(isSafe ? result.safePaths : result.skippedPaths).push_back(file.fullAbsolutePath());
				countCheckedFile();
			}
		}
		return result;
	});
}
