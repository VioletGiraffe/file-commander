#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "filesystem_types.hpp" // thin_io


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <functional>
#include <optional>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <vector>

// In display order
enum class FileCategory : uint8_t { Image, Video, Audio, Document, Text, Archive, Program, Other };
inline constexpr size_t FileCategoryCount = static_cast<size_t>(FileCategory::Other) + 1;

struct DatedPath
{
	QString path;
	time_t modificationTime = 0;

	[[nodiscard]] bool operator==(const DatedPath&) const = default;
};

// What a folder's thumbnail grid can be made of, in listing order. No hidden items.
// No online-only files either: making a thumbnail would download them.
struct ThumbnailGridSource
{
	QString folder; // Ends with a separator
	std::vector<DatedPath> pictures; // Images and videos
	std::vector<DatedPath> audio;
	std::vector<DatedPath> subfolders; // The paths end with a separator
	bool hasOnlineOnlyPictures = false;

	[[nodiscard]] bool empty() const noexcept { return pictures.empty() && audio.empty() && subfolders.empty() && !hasOnlineOnlyPictures; }
	[[nodiscard]] bool operator==(const ThumbnailGridSource&) const = default;
};

struct SizedItem
{
	QString name;
	uint64_t size = 0;
	bool isFolder = false;

	[[nodiscard]] bool operator==(const SizedItem&) const = default;
};

// How many of a folder's largest items are shown
inline constexpr size_t MaxSizedItems = 20;

// What a folder's list of its largest items is made of; the subfolders' sizes are not known yet. Hidden items included.
struct FolderSizesSource
{
	QString folder; // Ends with a separator
	std::vector<SizedItem> largestFiles; // At most MaxSizedItems, largest first
	uint64_t files = 0;
	uint64_t filesSize = 0;
	std::vector<QString> subfolders; // Names
};

struct ReadmeFile
{
	DatedPath file;
	uint64_t size = 0;
	bool isMarkdown = false;

	[[nodiscard]] bool operator==(const ReadmeFile&) const = default;
};

// The folder's direct contents
struct FolderSummary
{
	struct CategoryTotals
	{
		uint64_t files = 0;
		uint64_t size = 0;
	};

	struct DatedItem
	{
		QString name;
		time_t modificationTime = 0;
	};

	[[nodiscard]] const CategoryTotals& totals(FileCategory category) const { return categories[static_cast<size_t>(category)]; }

	uint64_t files = 0;
	uint64_t folders = 0;
	uint64_t filesSize = 0;
	std::array<CategoryTotals, FileCategoryCount> categories;
	// By modification time; empty when no item has one
	std::optional<DatedItem> oldest;
	std::optional<DatedItem> newest;
	ThumbnailGridSource thumbnailGridSource;
	std::optional<ReadmeFile> readme; // Never an online-only file: reading it would download it
	FolderSizesSource sizesSource;
};

// folder ends with a separator
[[nodiscard]] FolderSummary summarizeFolder(const QString& folder, const std::vector<thin_io::directory_entry>& entries);

// At most maxCount files, in natural name order:
//   Pictures - spread evenly over the list: the first ones are often shots of the same scene.
//   No pictures, but audio - the first file only: the tracks of an album have the same cover.
//   Neither - the first picture, else the first audio file, of each subfolder that has one. Lists up to maxCount subfolders, spread evenly.
// cancelled is called before each subfolder; the result is then incomplete.
[[nodiscard]] std::vector<DatedPath> chooseThumbnailGridFiles(ThumbnailGridSource source, size_t maxCount, const std::function<bool()>& cancelled);
