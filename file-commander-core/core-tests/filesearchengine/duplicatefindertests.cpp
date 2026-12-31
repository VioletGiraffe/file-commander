#include "duplicatefinder/cduplicatefinder.h"

#include "link_helpers.hpp"
#include "searchenginetesthelpers.h"


// Submodule includes
#include "file.hpp" // thin_io
#include "qt_paths.hpp" // thin_io
#include "qtcore_helpers/displayformatting.hpp"


#include <chrono>
#include <thread>

#ifndef _WIN32
#include <sys/stat.h> // chmod
#include <unistd.h> // geteuid
#endif

namespace {

struct FoundDuplicates
{
	std::vector<QStringList> sets; // The paths of each set, sorted
	std::vector<DuplicateSet> rawSets;
	CDuplicateFinder::Completion completion;
	std::optional<int> lastPercent;
	bool percentWentBack = false;
	bool completed = false; // False after a timeout
};

// Polls the finder as a UI does
[[nodiscard]] FoundDuplicates collect(CDuplicateFinder& finder)
{
	FoundDuplicates found;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
	while (std::chrono::steady_clock::now() < deadline)
	{
		CDuplicateFinder::Batch batch = finder.take();
		if (batch.percentCompared)
		{
			found.percentWentBack |= found.lastPercent && *found.lastPercent > *batch.percentCompared;
			found.lastPercent = batch.percentCompared;
		}
		for (DuplicateSet& set : batch.sets)
		{
			QStringList paths;
			for (const CFileSystemObject& file : set.files)
				paths.push_back(file.fullAbsolutePath());
			paths.sort();
			found.sets.push_back(std::move(paths));
			found.rawSets.push_back(std::move(set));
		}

		if (batch.completion)
		{
			found.completion = *batch.completion;
			found.completed = true;
			break;
		}
		std::this_thread::yield();
	}
	return found;
}

[[nodiscard]] FoundDuplicates findDuplicates(const FileSearchQuery& query)
{
	CDuplicateFinder finder{ query };
	FoundDuplicates found = collect(finder);
	REQUIRE(found.completed);
	CHECK(found.completion.status == CDuplicateFinder::Status::Finished);
	CHECK(found.lastPercent == 100);
	CHECK_FALSE(found.percentWentBack);
	CHECK_FALSE(finder.take().completion.has_value()); // Returned once
	return found;
}

[[nodiscard]] QStringList sorted(QStringList paths)
{
	paths.sort();
	return paths;
}

// Larger than three samples of 64 KB, so some bytes are in none of them
constexpr qsizetype sampledFileSize = 1024 * 1024;
constexpr qsizetype unsampledOffset = 100 * 1024;

[[nodiscard]] QByteArray dataWithByteAt(const qsizetype size, const qsizetype index, const char byte)
{
	QByteArray data(size, 'x');
	data[index] = byte;
	return data;
}

// Nullopt where it isn't implemented
[[nodiscard]] std::optional<uint64_t> bytesReadByThisProcess()
{
#ifdef _WIN32
	IO_COUNTERS counters{};
	REQUIRE(::GetProcessIoCounters(::GetCurrentProcess(), &counters));
	return counters.ReadTransferCount;
#else
	return std::nullopt;
#endif
}

// Makes the file unreadable while it lives
class UnreadableFile
{
public:
	explicit UnreadableFile(const QString& path) : _path{ path }
	{
#ifdef _WIN32
		REQUIRE(_file.open(thin_io::native_path(path).data(), thin_io::file::access_mode::Read, thin_io::file::sys_cache_mode::CachingEnabled,
			thin_io::file::sharing_mode::NoSharing));
#else
		REQUIRE(::chmod(QFile::encodeName(_path).constData(), 0) == 0);
#endif
	}

#ifndef _WIN32
	~UnreadableFile() { ::chmod(QFile::encodeName(_path).constData(), 0600); }
#endif

private:
	const QString _path;
	thin_io::file _file;
};

} // namespace

TEST_CASE("Duplicates - files with the same bytes are found whatever their names and folders", "[duplicates]")
{
	TempTree tree;
	const QString small1 = tree.makeFile(QSL("a.txt"), "small");
	const QString small2 = tree.makeFile(QSL("sub/other name.dat"), "small");
	const QString small3 = tree.makeFile(QSL("sub/deeper/a.txt"), "small");
	const QString large1 = tree.makeFile(QSL("large"), QByteArray(5000, 'l'));
	const QString large2 = tree.makeFile(QSL("sub/large"), QByteArray(5000, 'l'));
	tree.makeFile(QSL("same size"), "SMALL");
	tree.makeFile(QSL("sub/same name/a.txt"), "another size");

	const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });

	// The largest files first
	REQUIRE(found.sets.size() == 2);
	CHECK(found.sets[0] == sorted({ large1, large2 }));
	CHECK(found.sets[1] == sorted({ small1, small2, small3 }));
	CHECK(found.rawSets[1].fileSize() == 5);
	CHECK(found.rawSets[1].bytesToFree() == 10);
	CHECK(found.completion.filesFound == 7);
	CHECK(found.completion.unreadableFiles == 0);
	CHECK(found.completion.onlineOnlyFiles == 0);
}

TEST_CASE("Duplicates - only the files that match the query are compared", "[duplicates]")
{
	TempTree tree;
	const QString a = tree.makeFile(QSL("a.jpg"), "photo"), b = tree.makeFile(QSL("b.JPG"), "photo");
	tree.makeFile(QSL("c.png"), "photo");
	tree.makeFile(QSL("excluded/d.jpg"), "photo");

	const FoundDuplicates found = findDuplicates({ .roots = { tree.path() }, .excludedFolders = { QSL("excluded") }, .nameFilters = { QSL("*.jpg") },
		.itemType = FileSearchQuery::ItemType::Folders }); // Ignored

	REQUIRE(found.sets.size() == 1);
	CHECK(found.sets[0] == sorted({ a, b }));
	CHECK(found.completion.filesFound == 2);
}

TEST_CASE("Duplicates - without any the search still completes", "[duplicates]")
{
	TempTree tree;
	SECTION("No files") {}
	SECTION("Files of different sizes")
	{
		tree.makeFile(QSL("a"), "1");
		tree.makeFile(QSL("b"), "22");
	}
	SECTION("Empty files")
	{
		tree.makeFile(QSL("a"));
		tree.makeFile(QSL("b"));
	}

	CHECK(findDuplicates({ .roots = { tree.path() } }).sets.empty());
}

TEST_CASE("Duplicates - a single different byte tells files apart wherever it is", "[duplicates]")
{
	qsizetype index = 0;
	SECTION("The first byte") { index = 0; }
	SECTION("Outside of the samples") { index = unsampledOffset; }
	SECTION("The middle") { index = sampledFileSize / 2; }
	SECTION("The last byte") { index = sampledFileSize - 1; }
	CAPTURE(index);

	TempTree tree;
	tree.makeFile(QSL("a"), dataWithByteAt(sampledFileSize, index, 'a'));
	tree.makeFile(QSL("b"), dataWithByteAt(sampledFileSize, index, 'b'));

	CHECK(findDuplicates({ .roots = { tree.path() } }).sets.empty());
}

TEST_CASE("Duplicates - files whose samples overlap are compared whole", "[duplicates]")
{
	static constexpr qsizetype size = 100 * 1024; // Between one and two samples
	TempTree tree;
	const QString a = tree.makeFile(QSL("a"), QByteArray(size, 'x')), b = tree.makeFile(QSL("b"), QByteArray(size, 'x'));
	tree.makeFile(QSL("c"), dataWithByteAt(size, size - 1, 'c'));

	const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });
	REQUIRE(found.sets.size() == 1);
	CHECK(found.sets[0] == sorted({ a, b }));
}

TEST_CASE("Duplicates - several sets among files alike in size and samples and more than one comparison pass takes", "[duplicates]")
{
	TempTree tree;
	const QByteArray dataA = dataWithByteAt(sampledFileSize, unsampledOffset, 'a'), dataB = dataWithByteAt(sampledFileSize, unsampledOffset, 'b');
	QStringList filesA, filesB;
	for (int i = 0; i < 40; ++i)
	{
		filesA.push_back(tree.makeFile(QSL("a%1").arg(i), dataA));
		filesB.push_back(tree.makeFile(QSL("b%1").arg(i), dataB));
	}
	tree.makeFile(QSL("c"), dataWithByteAt(sampledFileSize, unsampledOffset, 'c'));

	FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });

	std::ranges::sort(found.sets, {}, [](const QStringList& paths) { return paths.front(); });
	REQUIRE(found.sets.size() == 2);
	CHECK(found.sets[0] == sorted(filesA));
	CHECK(found.sets[1] == sorted(filesB));
}

TEST_CASE("Duplicates - many different files alike in size and samples are not compared each with each", "[duplicates]")
{
	static constexpr int fileCount = 100;
	TempTree tree;
	QByteArray data(sampledFileSize, 'x');
	QStringList files;
	for (int i = 0; i < fileCount; ++i)
	{
		data[unsampledOffset] = static_cast<char>(i);
		files.push_back(tree.makeFile(QString::number(i), data));
	}
	const QString copy = tree.makeFile(QSL("copy"), data); // Of the last file

	const auto bytesReadBefore = bytesReadByThisProcess();
	const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });
	const auto bytesReadAfter = bytesReadByThisProcess();

	REQUIRE(found.sets.size() == 1);
	CHECK(found.sets[0] == sorted({ files.back(), copy }));
	// Comparing each with each would read a file about 50 times on average
	if (bytesReadBefore && bytesReadAfter)
		CHECK((*bytesReadAfter - *bytesReadBefore) / static_cast<uint64_t>(sampledFileSize * fileCount) < 4);
}

TEST_CASE("Duplicates - files that differ in different blocks", "[duplicates]")
{
	static constexpr qsizetype blockSize = 8 * 1024 * 1024; // The finder's
	static constexpr qsizetype size = 2 * blockSize + 200 * 1024 + 1; // Uncached reads need an aligned size: the last block does not have one
	static constexpr qsizetype offsetInLastBlock = 2 * blockSize + 50 * 1024; // Before the last sample
	TempTree tree;
	// The files listed first have no duplicates: the finder compares one file with all the others before it splits them
	tree.makeFile(QSL("0"), dataWithByteAt(size, unsampledOffset, '0'));
	tree.makeFile(QSL("1"), dataWithByteAt(size, unsampledOffset, '1'));
	const QString a = tree.makeFile(QSL("2"), dataWithByteAt(size, blockSize, '2'));
	tree.makeFile(QSL("3"), dataWithByteAt(size, blockSize - 1, '3'));
	const QString b = tree.makeFile(QSL("4"), dataWithByteAt(size, offsetInLastBlock, '4'));
	const QString aCopy = tree.makeFile(QSL("5"), dataWithByteAt(size, blockSize, '2'));
	const QString bCopy = tree.makeFile(QSL("6"), dataWithByteAt(size, offsetInLastBlock, '4'));

	FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });

	std::ranges::sort(found.sets, {}, [](const QStringList& paths) { return paths.front(); });
	REQUIRE(found.sets.size() == 2);
	CHECK(found.sets[0] == sorted({ a, aCopy }));
	CHECK(found.sets[1] == sorted({ b, bCopy }));
}

TEST_CASE("Duplicates - hard links to one file count as one file", "[duplicates]")
{
	TempTree tree;
	if (filesystemHasNoLinks(tree.path()))
	{
		WARN("The test filesystem has no links: test skipped");
		return;
	}

	const QString file = tree.makeFile(QSL("file"), "contents");
	REQUIRE(createHardLink(file, tree.path(QSL("hard link"))));

	SECTION("Without another copy") { CHECK(findDuplicates({ .roots = { tree.path() } }).sets.empty()); }
	SECTION("With another copy")
	{
		const QString copy = tree.makeFile(QSL("copy"), "contents");
		const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });
		REQUIRE(found.sets.size() == 1);
		CHECK(found.sets[0].size() == 2);
		CHECK(found.sets[0].contains(copy));
	}
}

TEST_CASE("Duplicates - a file also reached through a folder link is listed once by its own path", "[duplicates]")
{
	TempTree tree;
	if (filesystemHasNoLinks(tree.path()))
	{
		WARN("The test filesystem has no links: test skipped");
		return;
	}

	const QString file = tree.makeFile(QSL("folder/file"), "contents");
	// On either side of the folder in name order: the listing can reach a link before the folder
	REQUIRE(createDirectoryLink(tree.path(QSL("folder")), tree.path(QSL("a link"))));
	REQUIRE(createDirectoryLink(tree.path(QSL("folder")), tree.path(QSL("z link"))));

	SECTION("Without another copy") { CHECK(findDuplicates({ .roots = { tree.path() } }).sets.empty()); }
	SECTION("With another copy")
	{
		const QString copy = tree.makeFile(QSL("copy"), "contents");
		const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });
		REQUIRE(found.sets.size() == 1);
		CHECK(found.sets[0] == sorted({ copy, file }));
	}
}

TEST_CASE("Duplicates - a symbolic link to a file is not a duplicate of anything", "[duplicates]")
{
	TempTree tree;
	if (filesystemHasNoLinks(tree.path()))
	{
		WARN("The test filesystem has no links: test skipped");
		return;
	}

	const QString target = tree.makeFile(QSL("target.dat"), "contents");
	if (!createFileSymlink(target, tree.path(QSL("link.txt"))))
	{
		REQUIRE_FALSE(qEnvironmentVariableIsSet("FILE_OPERATIONS_TEST_SYMLINKS"));
		WARN("Symbolic links cannot be created: test skipped");
		return;
	}
	tree.makeFile(QSL("copy.txt"), "contents");

	SECTION("The target is found too")
	{
		const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });
		REQUIRE(found.sets.size() == 1);
		CHECK(found.sets[0] == sorted({ target, tree.path(QSL("copy.txt")) }));
	}
	SECTION("The target does not match the query") { CHECK(findDuplicates({ .roots = { tree.path() }, .nameFilters = { QSL("*.txt") } }).sets.empty()); }
}

TEST_CASE("Duplicates - an unreadable file is counted and does not hide the duplicates among the others", "[duplicates]")
{
#ifndef _WIN32
	if (::geteuid() == 0)
	{
		WARN("Root reads every file: test skipped");
		return;
	}
#endif
	TempTree tree;
#ifndef _WIN32
	if (filesystemIsFatFamily(tree.path()))
	{
		WARN("The test filesystem has no permissions: test skipped");
		return;
	}
#endif

	const QStringList files{ tree.makeFile(QSL("a"), "contents"), tree.makeFile(QSL("b"), "contents"), tree.makeFile(QSL("c"), "contents") };
	for (const QString& unreadable : files)
	{
		CAPTURE(unreadable);
		const UnreadableFile lock{ unreadable };
		const FoundDuplicates found = findDuplicates({ .roots = { tree.path() } });

		QStringList readable = files;
		readable.removeOne(unreadable);
		REQUIRE(found.sets.size() == 1);
		CHECK(found.sets[0] == readable);
		CHECK(found.completion.unreadableFiles == 1);
	}
}

TEST_CASE("Duplicates - a search cancelled at any moment completes and keeps only whole sets", "[duplicates]")
{
	TempTree tree;
	static constexpr size_t setCount = 20;
	for (size_t i = 0; i < setCount; ++i)
	{
		const QByteArray data(sampledFileSize + static_cast<qsizetype>(i), 'x');
		tree.makeFile(QSL("a%1").arg(i), data);
		tree.makeFile(QSL("b%1").arg(i), data);
	}

	for (int i = 0; i < 40; ++i)
	{
		const auto delay = std::chrono::microseconds{ i * 250 };
		CAPTURE(delay.count());
		CDuplicateFinder finder{ FileSearchQuery{ .roots = { tree.path() } } };
		std::this_thread::sleep_for(delay);
		finder.cancel();

		const FoundDuplicates found = collect(finder);
		REQUIRE(found.completed);
		CHECK(found.completion.status != CDuplicateFinder::Status::Failed);
		if (found.completion.status == CDuplicateFinder::Status::Finished)
			CHECK(found.sets.size() == setCount);
		else
			CHECK(found.sets.size() <= setCount);
		CHECK(std::ranges::all_of(found.sets, [](const QStringList& paths) { return paths.size() == 2; }));
	}
}

TEST_CASE("Duplicates - a finder can be destroyed at any moment", "[duplicates]")
{
	TempTree tree;
	for (int i = 0; i < 10; ++i)
		tree.makeFile(QSL("%1").arg(i), QByteArray(sampledFileSize, 'x'));

	for (int i = 0; i < 40; ++i)
	{
		const CDuplicateFinder finder{ FileSearchQuery{ .roots = { tree.path() } } };
		std::this_thread::sleep_for(std::chrono::microseconds{ i * 100 });
	}
}

TEST_CASE("Duplicates - the completion text mentions whatever makes the results incomplete", "[duplicates]")
{
	using Status = CDuplicateFinder::Status;
	const DuplicateTotals found{ .sets = 2, .files = 5, .bytesToFree = 100 };

	CHECK(duplicateSearchCompletionText({ .status = Status::Finished, .filesFound = 10, .msElapsed = 1500 }, found)
		== QSL("2 sets of duplicates, 5 files: up to %1 can be freed. Files searched: 10 in 1.5 s.").arg(fileSizeToString(100)));
	CHECK(duplicateSearchCompletionText({ .status = Status::Finished, .onlineOnlyFiles = 3, .unreadableFiles = 4 }, {})
		== QSL("No duplicates found. Online-only files skipped: 3. Files that could not be read: 4. Files searched: 0 in 0.0 s."));
	CHECK(duplicateSearchCompletionText({ .status = Status::Cancelled }, found).startsWith(QSL("Stopped before the end. 2 sets")));
	CHECK(duplicateSearchCompletionText({ .status = Status::Failed }, { .sets = 1, .files = 2 }).startsWith(QSL("The search failed before the end. 1 set of")));
}
