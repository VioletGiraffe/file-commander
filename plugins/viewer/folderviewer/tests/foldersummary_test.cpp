#include "foldersummary.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "directoryscan/thinioqstring.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <filesystem>
#include <optional>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include <utility>
#include <vector>

namespace {

void createFile(const QString& path, const qsizetype size = 1)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write(QByteArray(size, 'x')) == size);
}

[[nodiscard]] QString nameOf(const thin_io::directory_entry& entry)
{
	return QString::fromStdU16String(std::filesystem::path{ entry.name }.u16string());
}

void setModificationTime(const QString& path, const time_t time)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::ReadWrite));
	REQUIRE(file.setFileTime(QDateTime::fromSecsSinceEpoch(time), QFileDevice::FileModificationTime));
}

[[nodiscard]] std::vector<thin_io::directory_entry> listed(const QString& folder)
{
	auto entries = listDirectoryWithDetails(folder);
	REQUIRE(entries.has_value());
	return std::move(*entries);
}

[[nodiscard]] FolderSummary summaryOf(const QString& folder)
{
	return summarizeFolder(folder, listed(folder));
}

// Relative to folder
[[nodiscard]] QStringList chosenFiles(const QString& folder, const size_t maxCount)
{
	QStringList names;
	for (const DatedPath& file : chooseThumbnailGridFiles(summaryOf(folder).thumbnailGridSource, maxCount, [] { return false; }))
	{
		CHECK(file.modificationTime != 0);
		REQUIRE(file.path.startsWith(folder));
		names.push_back(file.path.mid(folder.size()));
	}
	return names;
}

struct TestFolder
{
	TestFolder() { REQUIRE(dir.isValid()); }

	QTemporaryDir dir;
	const QString path = dir.path() + '/';
};

}

TEST_CASE("Summary: files are counted and sized by category", "[summary]")
{
	const TestFolder folder;
	createFile(folder.path + "a.jpg", 10);
	createFile(folder.path + "b.PNG", 20);
	createFile(folder.path + "clip.mp4", 100);
	createFile(folder.path + "song.mp3", 5);
	createFile(folder.path + "report.pdf", 7);
	createFile(folder.path + "main.cpp", 3);
	createFile(folder.path + "module.ts", 2);
	createFile(folder.path + "backup.7z", 50);
	createFile(folder.path + "tool.dll", 30);
	createFile(folder.path + "data.unknownextension", 9);
	createFile(folder.path + "NoExtensionAtAll", 4);
	REQUIRE(QDir{ folder.path }.mkpath("sub"));
	createFile(folder.path + "sub/nested.jpg", 1000);

	const FolderSummary summary = summaryOf(folder.path);
	CHECK(summary.files == 11);
	CHECK(summary.folders == 1);
	CHECK(summary.filesSize == 240);

	const auto check = [&summary](const FileCategory category, const uint64_t files, const uint64_t size) {
		INFO("Category " << static_cast<int>(category));
		CHECK(summary.totals(category).files == files);
		CHECK(summary.totals(category).size == size);
	};
	check(FileCategory::Image, 2, 30);
	check(FileCategory::Video, 1, 100);
	check(FileCategory::Audio, 1, 5);
	check(FileCategory::Document, 1, 7);
	check(FileCategory::Text, 2, 5);
	check(FileCategory::Archive, 1, 50);
	check(FileCategory::Program, 1, 30);
	check(FileCategory::Other, 2, 13);
}

TEST_CASE("Summary: the sizes list gets the largest files and every subfolder", "[summary]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	const QString folder = dir.path() + '/';
	// Created smallest first, so every one of them enters the largest files
	for (int size = 1; size <= static_cast<int>(MaxSizedItems) + 5; ++size)
		createFile(folder + QString::number(1000 + size), size);
	REQUIRE(QDir{ folder }.mkpath("sub/deeper"));

	const FolderSizesSource source = summaryOf(folder).sizesSource;
	CHECK(source.folder == folder);
	CHECK(source.files == MaxSizedItems + 5);
	CHECK(source.filesSize == (MaxSizedItems + 5) * (MaxSizedItems + 6) / 2);
	CHECK(source.subfolders == std::vector<QString>{ "sub" });
	REQUIRE(source.largestFiles.size() == MaxSizedItems);
	CHECK(source.largestFiles.front() == SizedItem{ .name = "1025", .size = 25 });
	CHECK(source.largestFiles.back() == SizedItem{ .name = "1006", .size = 6 });
}

TEST_CASE("Summary: the oldest and the newest item", "[summary]")
{
	const TestFolder folder;
	CHECK_FALSE(summaryOf(folder.path).oldest);
	CHECK_FALSE(summaryOf(folder.path).newest);

	createFile(folder.path + "middle.txt");
	createFile(folder.path + "old.txt");
	createFile(folder.path + "new.txt");
	setModificationTime(folder.path + "middle.txt", 1'500'000'000);
	setModificationTime(folder.path + "old.txt", 1'400'000'000);
	setModificationTime(folder.path + "new.txt", 1'600'000'000);

	const FolderSummary summary = summaryOf(folder.path);
	REQUIRE(summary.oldest);
	REQUIRE(summary.newest);
	CHECK(summary.oldest->name == "old.txt");
	CHECK(summary.oldest->modificationTime == 1'400'000'000);
	CHECK(summary.newest->name == "new.txt");
	CHECK(summary.newest->modificationTime == 1'600'000'000);
}

TEST_CASE("Thumbnail grid: pictures are spread evenly in natural order", "[thumbnailgrid]")
{
	const TestFolder folder;
	for (int i = 1; i <= 12; ++i)
		createFile(folder.path + QStringLiteral("img%1.jpg").arg(i));
	createFile(folder.path + "song.mp3");
	createFile(folder.path + "notes.txt");
	REQUIRE(QDir{ folder.path }.mkpath("sub"));
	createFile(folder.path + "sub/nested.jpg");

	CHECK(chosenFiles(folder.path, 4) == QStringList{ "img1.jpg", "img4.jpg", "img7.jpg", "img10.jpg" });
	CHECK(chosenFiles(folder.path, 12).size() == 12);
	CHECK(chosenFiles(folder.path, 100).size() == 12);
	CHECK(chosenFiles(folder.path, 100).back() == "img12.jpg");
}

TEST_CASE("Thumbnail grid: one audio file stands for a music folder", "[thumbnailgrid]")
{
	const TestFolder folder;
	createFile(folder.path + "10 last.mp3");
	createFile(folder.path + "2 first.mp3");
	CHECK(chosenFiles(folder.path, 24) == QStringList{ "2 first.mp3" });
}

TEST_CASE("Thumbnail grid: a folder without pictures shows one per subfolder - one level down only", "[thumbnailgrid]")
{
	const TestFolder folder;
	createFile(folder.path + "readme.txt");
	for (const char* subfolder : { "album 2", "album 10", "music", "empty", "nested/deeper" })
		REQUIRE(QDir{ folder.path }.mkpath(subfolder));
	createFile(folder.path + "album 2/b.jpg");
	createFile(folder.path + "album 2/a.jpg");
	createFile(folder.path + "album 2/0.mp3");
	createFile(folder.path + "album 10/c.png");
	createFile(folder.path + "music/track.flac");
	createFile(folder.path + "nested/deeper/d.jpg");

	CHECK(chosenFiles(folder.path, 24) == QStringList{ "album 2/a.jpg", "album 10/c.png", "music/track.flac" });

	const auto cancelled = chooseThumbnailGridFiles(summaryOf(folder.path).thumbnailGridSource, 24, [] { return true; });
	CHECK(cancelled.empty());
}

TEST_CASE("Thumbnail grid: a change inside a subfolder changes the source", "[thumbnailgrid]")
{
	const TestFolder folder;
	REQUIRE(QDir{ folder.path }.mkpath("album"));
	std::vector<thin_io::directory_entry> entries = listed(folder.path);
	REQUIRE(entries.size() == 1);

	const ThumbnailGridSource source = summarizeFolder(folder.path, entries).thumbnailGridSource;
	CHECK(source == summarizeFolder(folder.path, entries).thumbnailGridSource);

	entries.front().times.last_write.seconds += 10; // As adding or removing a file does
	CHECK_FALSE(source == summarizeFolder(folder.path, entries).thumbnailGridSource);
}

TEST_CASE("Thumbnail grid: online-only files are never chosen", "[thumbnailgrid]")
{
	const TestFolder folder;
	createFile(folder.path + "local.jpg");
	createFile(folder.path + "online.jpg");
	REQUIRE(QDir{ folder.path }.mkpath("sub"));
	createFile(folder.path + "sub/nested.jpg");

	const auto choose = [&folder](const QStringList& onlineOnlyFiles) {
		std::vector<thin_io::directory_entry> entries = listed(folder.path);
		for (thin_io::directory_entry& entry : entries)
			entry.attributes.contents_not_local = onlineOnlyFiles.contains(nameOf(entry));

		const FolderSummary summary = summarizeFolder(folder.path, entries);
		CHECK(summary.totals(FileCategory::Image).files == 2);
		CHECK(summary.thumbnailGridSource.hasOnlineOnlyPictures == !onlineOnlyFiles.isEmpty());

		return chooseThumbnailGridFiles(summary.thumbnailGridSource, 24, [] { return false; });
	};

	CHECK(choose({}).size() == 2);

	const auto chosen = choose({ "online.jpg" });
	REQUIRE(chosen.size() == 1);
	CHECK(chosen.front().path == folder.path + "local.jpg");

	// Not the subfolder's picture either: this folder has its own
	CHECK(choose({ "local.jpg", "online.jpg" }).empty());
}

TEST_CASE("Summary: the preferred README is chosen by its extension and never an online-only one", "[summary]")
{
	const TestFolder folder;
	for (const char* const name : { "README", "Readme.TXT", "readme.md", "README.html", "README.ru.md", "notes.md" })
		createFile(folder.path + name, 5);
	REQUIRE(QDir{ folder.path }.mkpath("readme.markdown")); // A folder

	const auto choose = [&folder](const QStringList& onlineOnlyFiles) {
		std::vector<thin_io::directory_entry> entries = listed(folder.path);
		for (thin_io::directory_entry& entry : entries)
			entry.attributes.contents_not_local = onlineOnlyFiles.contains(nameOf(entry));
		return summarizeFolder(folder.path, entries).readme;
	};

	const std::optional<ReadmeFile> markdown = choose({});
	REQUIRE(markdown);
	CHECK(markdown->file.path == folder.path + "readme.md");
	CHECK(markdown->file.modificationTime != 0);
	CHECK(markdown->size == 5);
	CHECK(markdown->isMarkdown);

	const std::optional<ReadmeFile> text = choose({ "readme.md" });
	REQUIRE(text);
	CHECK(text->file.path == folder.path + "Readme.TXT");
	CHECK(!text->isMarkdown);

	const std::optional<ReadmeFile> withoutExtension = choose({ "readme.md", "Readme.TXT" });
	REQUIRE(withoutExtension);
	CHECK(withoutExtension->file.path == folder.path + "README");

	CHECK(!choose({ "readme.md", "Readme.TXT", "README" }));
}

TEST_CASE("Thumbnail grid: hidden items are counted but not shown", "[thumbnailgrid]")
{
	const TestFolder folder;
	createFile(folder.path + "visible.jpg");
	createFile(folder.path + ".hidden.jpg");

	std::vector<thin_io::directory_entry> entries = listed(folder.path);
	for (thin_io::directory_entry& entry : entries)
		entry.attributes.hidden = nameOf(entry) == ".hidden.jpg"; // Windows hides by the attribute alone

	const FolderSummary summary = summarizeFolder(folder.path, entries);
	CHECK(summary.files == 2);
	REQUIRE(summary.thumbnailGridSource.pictures.size() == 1);
	CHECK(summary.thumbnailGridSource.pictures.front().path == folder.path + "visible.jpg");
}
