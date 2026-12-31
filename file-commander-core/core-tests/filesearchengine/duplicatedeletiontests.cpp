#include "duplicatefinder/cduplicatedeletioncheck.h"
#include "duplicatefinder/cmarkedduplicateset.h"

#include "link_helpers.hpp"
#include "searchenginetesthelpers.h"


DISABLE_COMPILER_WARNINGS
#include <QDateTime>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <thread>

namespace {

[[nodiscard]] CFileSystemObject fileInMemory(const QString& path, const time_t modificationTime)
{
	return CFileSystemObject{ CFileSystemObjectProperties{ .fullPath = path, .type = File, .exists = true, .size = 100, .modificationTime = modificationTime } };
}

// In E:/Backup, D:/Photos, D:/Photos/Old and D:/Photos2
[[nodiscard]] CMarkedDuplicateSet fourFiles()
{
	return CMarkedDuplicateSet{ DuplicateSet{ .files = {
		fileInMemory(QSL("E:/Backup/a"), 20), fileInMemory(QSL("D:/Photos/a"), 30), fileInMemory(QSL("D:/Photos/Old/a"), 10), fileInMemory(QSL("D:/Photos2/a"), 30)
	} } };
}

[[nodiscard]] std::vector<bool> marksOf(const CMarkedDuplicateSet& set)
{
	std::vector<bool> marks;
	for (size_t i = 0; i < set.set().files.size(); ++i)
		marks.push_back(set.isMarked(i));
	CHECK(set.markedCount() == static_cast<size_t>(std::ranges::count(marks, true)));
	return marks;
}

[[nodiscard]] CDuplicateDeletionCheck::Result checkDeletion(std::vector<DuplicatesToDelete> sets)
{
	CDuplicateDeletionCheck check{ std::move(sets) };
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 10 };
	while (!check.finished() && std::chrono::steady_clock::now() < deadline)
		std::this_thread::yield();
	REQUIRE(check.finished());
	REQUIRE(check.result().has_value());
	return *check.result();
}

void setModificationTime(const QString& path, const QDateTime& time)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::ReadWrite));
	REQUIRE(file.setFileTime(time, QFile::FileModificationTime));
}

} // namespace

TEST_CASE("Duplicate marks - the last unmarked file can't be marked", "[duplicates]")
{
	CMarkedDuplicateSet set{ DuplicateSet{ .files = { fileInMemory(QSL("C:/a"), 1), fileInMemory(QSL("C:/b"), 1) } } };

	CHECK(set.setMarked(0, true));
	CHECK(set.setMarked(0, true)); // Marked already
	CHECK_FALSE(set.setMarked(1, true));
	CHECK(marksOf(set) == std::vector{ true, false });

	CHECK(set.setMarked(0, false));
	CHECK(set.setMarked(1, true));
	CHECK(marksOf(set) == std::vector{ false, true });
}

TEST_CASE("Duplicate marks - all but the newest or the oldest replace the marks and leave the first of equally old files", "[duplicates]")
{
	CMarkedDuplicateSet set = fourFiles();
	REQUIRE(set.setMarked(1, true));

	set.markAllButNewest();
	CHECK(marksOf(set) == std::vector{ true, false, true, true });
	set.markAllButOldest();
	CHECK(marksOf(set) == std::vector{ true, true, false, true });
	set.unmarkAll();
	CHECK(marksOf(set) == std::vector{ false, false, false, false });
}

TEST_CASE("Duplicate marks - files in a folder are marked only while a file outside of it stays", "[duplicates]")
{
	CMarkedDuplicateSet set = fourFiles();

	set.markFilesInFolder(QSL("D:/Photos/")); // And below, but not D:/Photos2
	CHECK(marksOf(set) == std::vector{ false, true, true, false });
	set.markFilesInFolder(QSL("E:/Backup/")); // Adds to the marks
	CHECK(marksOf(set) == std::vector{ true, true, true, false });
	set.markFilesInFolder(QSL("D:/Photos2/"));
	CHECK(marksOf(set) == std::vector{ true, true, true, false });

	set.unmarkAll();
	set.markFilesInFolder(QSL("D:/Other/"));
	CHECK(set.markedCount() == 0);

	CMarkedDuplicateSet setInOneFolder{ DuplicateSet{ .files = { fileInMemory(QSL("D:/x/a"), 1), fileInMemory(QSL("D:/x/y/a"), 1) } } };
	setInOneFolder.markFilesInFolder(QSL("D:/x/"));
	CHECK(setInOneFolder.markedCount() == 0);
}

TEST_CASE("Duplicate marks - the marks stay on their files when others are removed", "[duplicates]")
{
	CMarkedDuplicateSet set = fourFiles();
	REQUIRE(set.setMarked(0, true));
	REQUIRE(set.setMarked(2, true));

	set.removeFiles([](const CFileSystemObject& file) { return file.fullAbsolutePath() == QSL("E:/Backup/a"); });
	CHECK(set.set().files.size() == 3);
	CHECK(marksOf(set) == std::vector{ false, true, false });

	// Only the marked file is left: one file always stays unmarked
	set.removeFiles([](const CFileSystemObject& file) { return file.fullAbsolutePath() != QSL("D:/Photos/Old/a"); });
	CHECK(marksOf(set) == std::vector{ false });
}

TEST_CASE("Duplicate deletion check - only files that leave a separate unchanged copy are safe", "[duplicates]")
{
	TempTree tree;
	const QString keptPath = tree.makeFile(QSL("kept"), "contents"), deletedPath = tree.makeFile(QSL("deleted"), "contents");
	const CFileSystemObject kept{ keptPath }, deleted{ deletedPath };
	std::vector<CFileSystemObject> filesToKeep{ kept };
	bool safe = false;

	SECTION("Nothing has changed") { safe = true; }
	SECTION("The file to keep is gone") { REQUIRE(QFile::remove(keptPath)); }
	SECTION("The file to keep has another size") { tree.makeFile(QSL("kept"), "other contents"); }
	SECTION("The file to keep has another date") { setModificationTime(keptPath, QDateTime::currentDateTime().addDays(-1)); }
	SECTION("The file to keep was changed through another hard link")
	{
		if (filesystemHasNoLinks(tree.path()))
		{
			WARN("The test filesystem has no links: test skipped");
			return;
		}
		REQUIRE(createHardLink(keptPath, tree.path(QSL("hard link"))));
		tree.makeFile(QSL("hard link"), "other contents");
	}
	SECTION("The file to delete is gone") { REQUIRE(QFile::remove(deletedPath)); }
	SECTION("The file to delete has another size") { tree.makeFile(QSL("deleted"), "other contents"); }
	SECTION("The file to delete has another date") { setModificationTime(deletedPath, QDateTime::currentDateTime().addDays(-1)); }
	SECTION("One of two files to keep is gone")
	{
		filesToKeep.insert(filesToKeep.begin(), CFileSystemObject{ tree.makeFile(QSL("kept too"), "contents") });
		REQUIRE(QFile::remove(tree.path(QSL("kept too"))));
		safe = true;
	}
	SECTION("Both are one file on disk")
	{
		if (filesystemHasNoLinks(tree.path()))
		{
			WARN("The test filesystem has no links: test skipped");
			return;
		}
		REQUIRE(QFile::remove(keptPath));
		REQUIRE(createHardLink(deletedPath, keptPath));
		filesToKeep = { CFileSystemObject{ keptPath } };
	}

	const CDuplicateDeletionCheck::Result result = checkDeletion({ { .filesToKeep = filesToKeep, .filesToDelete = { deleted } } });
	CHECK(result.safePaths == (safe ? QStringList{ deletedPath } : QStringList{}));
	CHECK(result.skippedPaths == (safe ? QStringList{} : QStringList{ deletedPath }));
}

TEST_CASE("Duplicate deletion check - a changed file affects only its own set", "[duplicates]")
{
	TempTree tree;
	const auto file = [&tree](const QString& name) { return CFileSystemObject{ tree.makeFile(name, "contents") }; };
	std::vector<DuplicatesToDelete> sets{
		{ .filesToKeep = { file(QSL("a1")) }, .filesToDelete = { file(QSL("a2")), file(QSL("a3")) } },
		{ .filesToKeep = { file(QSL("b1")) }, .filesToDelete = { file(QSL("b2")) } }
	};
	REQUIRE(QFile::remove(tree.path(QSL("b1"))));
	REQUIRE(QFile::remove(tree.path(QSL("a3"))));

	const CDuplicateDeletionCheck::Result result = checkDeletion(std::move(sets));
	CHECK(result.safePaths == QStringList{ tree.path(QSL("a2")) });
	CHECK(result.skippedPaths == QStringList{ tree.path(QSL("a3")), tree.path(QSL("b2")) });
	CHECK(checkDeletion({}).safePaths.isEmpty());
}
