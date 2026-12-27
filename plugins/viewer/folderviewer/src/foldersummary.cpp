#include "foldersummary.h"

#include "cfilesystemobject.h"


// Submodule includes
#include "directoryscan/thinioqstring.h"
#include "qtcore_helpers/qstring_hash.hpp"
#include "utils/naturalsorting/cnaturalsorterqcollator.h"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QMimeDatabase>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <stdint.h>
#include <utility>

namespace {

using CategoryByExtension = ankerl::unordered_dense::map<QString, FileCategory, QStringHash, std::equal_to<>>;

// Text formats are missing on purpose: the MIME database finds them.
// ts is listed as text: the MIME database has it as a video format, but it is more often TypeScript.
[[nodiscard]] const CategoryByExtension& knownExtensions()
{
	static const CategoryByExtension categories = [] {
		CategoryByExtension result;
		const auto add = [&result](const FileCategory category, const QLatin1StringView extensions) {
			for (const QString& extension : QString{ extensions }.split(' '))
				result.emplace(extension, category);
		};

		add(FileCategory::Image, QLatin1StringView{ "jpg jpeg jpe jfif png gif bmp webp tif tiff heic heif avif jxl jp2 svg svgz ico icns tga dds psd xcf kra "
			"exr hdr pcx ppm pgm pbm dng cr2 cr3 nef arw orf rw2 raf pef srw" });
		add(FileCategory::Video, QLatin1StringView{ "mp4 m4v mkv webm avi mov wmv flv mpg mpeg m2ts mts vob 3gp ogv divx" });
		add(FileCategory::Audio, QLatin1StringView{ "mp3 flac wav ogg oga opus m4a m4b aac wma aiff aif ape wv mid midi mka" });
		add(FileCategory::Document, QLatin1StringView{ "pdf doc docx docm dot dotx rtf odt ods odp odg xls xlsx xlsm xlsb ppt pptx pptm pps ppsx epub mobi azw3 fb2 "
			"djvu chm xps pages numbers key" });
		add(FileCategory::Text, QLatin1StringView{ "ts" });
		add(FileCategory::Archive, QLatin1StringView{ "zip 7z rar tar gz tgz bz2 tbz2 xz txz zst lz4 lzma cab iso img dmg jar deb rpm" });
		add(FileCategory::Program, QLatin1StringView{ "exe dll com msi msix sys ocx so dylib a lib o obj pdb appimage apk class pyc wasm" });
		return result;
	}();
	return categories;
}

class CFileCategorizer
{
public:
	[[nodiscard]] FileCategory categoryOf(const CFileSystemObject& file)
	{
		const QString extension = file.extension().toString().toLower();
		// A name without an extension can be a known text file, such as Makefile
		if (extension.isEmpty())
			return textOrOther(file.fullName().toString());

		if (const auto known = knownExtensions().find(extension); known != knownExtensions().end())
			return known->second;

		const auto [it, isNew] = _categoryByOtherExtension.try_emplace(extension, FileCategory::Other);
		if (isNew)
			it->second = textOrOther("a." + extension);
		return it->second;
	}

private:
	[[nodiscard]] FileCategory textOrOther(const QString& fileName) const
	{
		const QList<QMimeType> types = _mimeDatabase.mimeTypesForFileName(fileName);
		const bool isText = std::ranges::any_of(types, [](const QMimeType& type) { return type.inherits(QStringLiteral("text/plain")); });
		return isText ? FileCategory::Text : FileCategory::Other;
	}

private:
	QMimeDatabase _mimeDatabase;
	CategoryByExtension _categoryByOtherExtension;
};

void addToLargestFiles(std::vector<SizedItem>& largestFiles, const CFileSystemObject& file)
{
	if (largestFiles.size() == MaxSizedItems)
	{
		if (file.size() <= largestFiles.back().size)
			return;
		largestFiles.pop_back();
	}
	const auto it = std::ranges::upper_bound(largestFiles, file.size(), std::greater{}, &SizedItem::size);
	largestFiles.insert(it, { .name = file.fullName().toString(), .size = file.size() });
}

struct ReadmeExtension
{
	QLatin1StringView extension;
	bool isMarkdown = false;
};

// The preferred ones first
constexpr std::array readmeExtensions{ ReadmeExtension{ QLatin1StringView{ "md" }, true }, ReadmeExtension{ QLatin1StringView{ "markdown" }, true },
	ReadmeExtension{ QLatin1StringView{ "rst" } }, ReadmeExtension{ QLatin1StringView{ "txt" } }, ReadmeExtension{ QLatin1StringView{ "" } } };

// Index in readmeExtensions. Empty for a file that is not a README.
[[nodiscard]] std::optional<size_t> readmeRank(const CFileSystemObject& file)
{
	if (!file.isFile() || file.name().compare(QLatin1StringView{ "readme" }, Qt::CaseInsensitive) != 0)
		return {};

	const auto it = std::ranges::find_if(readmeExtensions, [&file](const ReadmeExtension& candidate) {
		return file.extension().compare(candidate.extension, Qt::CaseInsensitive) == 0;
	});
	return it != readmeExtensions.end() ? std::optional{ static_cast<size_t>(it - readmeExtensions.begin()) } : std::nullopt;
}

[[nodiscard]] bool isOnlineOnly(const thin_io::directory_entry& entry)
{
	const thin_io::entry_status& status = entry.link_target ? *entry.link_target : entry;
	return status.attributes.contents_not_local;
}

[[nodiscard]] DatedPath firstByName(const std::vector<DatedPath>& paths)
{
	return *std::ranges::min_element(paths, NaturalSort::lessCaseInsensitive, &DatedPath::path);
}

// In natural name order
[[nodiscard]] std::vector<DatedPath> evenlySpaced(std::vector<DatedPath> items, const size_t maxCount)
{
	std::ranges::sort(items, NaturalSort::lessCaseInsensitive, &DatedPath::path);
	if (items.size() <= maxCount)
		return items;

	std::vector<DatedPath> result;
	result.reserve(maxCount);
	for (size_t i = 0; i < maxCount; ++i)
		result.push_back(std::move(items[i * items.size() / maxCount]));
	return result;
}

}

FolderSummary summarizeFolder(const QString& folder, const std::vector<thin_io::directory_entry>& entries)
{
	FolderSummary summary;
	ThumbnailGridSource& gridSource = summary.thumbnailGridSource;
	gridSource.folder = folder;
	summary.sizesSource.folder = folder;
	CFileCategorizer categorizer;
	size_t bestReadmeRank = SIZE_MAX;

	for (const thin_io::directory_entry& entry : entries)
	{
		const CFileSystemObject item{ folder, entry };
		const time_t time = item.modificationTime();
		if (time != 0)
		{
			if (!summary.oldest || time < summary.oldest->modificationTime)
				summary.oldest = { item.fullName().toString(), time };
			if (!summary.newest || time > summary.newest->modificationTime)
				summary.newest = { item.fullName().toString(), time };
		}

		if (item.isDir())
		{
			++summary.folders;
			summary.sizesSource.subfolders.push_back(item.fullName().toString());
			if (!item.isHidden())
				gridSource.subfolders.push_back({ item.fullAbsolutePath(), time });
			continue;
		}

		const FileCategory category = categorizer.categoryOf(item);
		FolderSummary::CategoryTotals& totals = summary.categories[static_cast<size_t>(category)];
		++totals.files;
		totals.size += item.size();
		++summary.files;
		summary.filesSize += item.size();
		addToLargestFiles(summary.sizesSource.largestFiles, item);

		if (const std::optional<size_t> rank = readmeRank(item); rank && *rank < bestReadmeRank && !isOnlineOnly(entry))
		{
			bestReadmeRank = *rank;
			summary.readme = { .file = { item.fullAbsolutePath(), time }, .size = item.size(), .isMarkdown = readmeExtensions[*rank].isMarkdown };
		}

		if (item.isHidden())
			continue;

		const bool isPicture = category == FileCategory::Image || category == FileCategory::Video;
		if (isOnlineOnly(entry))
			gridSource.hasOnlineOnlyPictures |= isPicture;
		else if (isPicture)
			gridSource.pictures.push_back({ item.fullAbsolutePath(), time });
		else if (category == FileCategory::Audio)
			gridSource.audio.push_back({ item.fullAbsolutePath(), time });
	}

	summary.sizesSource.files = summary.files;
	summary.sizesSource.filesSize = summary.filesSize;
	return summary;
}

std::vector<DatedPath> chooseThumbnailGridFiles(ThumbnailGridSource source, const size_t maxCount, const std::function<bool()>& cancelled)
{
	if (!source.pictures.empty())
		return evenlySpaced(std::move(source.pictures), maxCount);

	if (!source.audio.empty())
		return { firstByName(source.audio) };

	// The folder has pictures of its own, so the subfolders' would misrepresent it
	if (source.hasOnlineOnlyPictures)
		return {};

	std::vector<DatedPath> files;
	for (const DatedPath& subfolder : evenlySpaced(std::move(source.subfolders), maxCount))
	{
		if (cancelled())
			break;

		const auto entries = listDirectoryWithDetails(subfolder.path);
		if (!entries)
			continue;

		const ThumbnailGridSource contents = summarizeFolder(subfolder.path, *entries).thumbnailGridSource;
		if (const std::vector<DatedPath>& candidates = !contents.pictures.empty() ? contents.pictures : contents.audio; !candidates.empty())
			files.push_back(firstByName(candidates));
	}
	return files;
}
