#include "foldersizes.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "threading/cthreadpool.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <future>
#include <stddef.h>
#include <stdint.h>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {

void createFile(const QString& path, const qsizetype size)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write(QByteArray(size, 'x')) == size);
}

// Polls the scan as the UI does
[[nodiscard]] bool finishesInTime(const CFolderSizeScan& scan)
{
	const auto deadline = std::chrono::steady_clock::now() + 10s;
	while (!scan.finished())
	{
		if (std::chrono::steady_clock::now() > deadline)
			return false;
		std::this_thread::sleep_for(1ms);
	}
	return true;
}

}

TEST_CASE("Folder sizes: the scan finds each folder's recursive size", "[foldersizes]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	const QString folder = dir.path() + '/';
	REQUIRE(QDir{ folder }.mkpath("a/deep/deeper"));
	REQUIRE(QDir{ folder }.mkpath("b"));
	REQUIRE(QDir{ folder }.mkpath("empty"));
	createFile(folder + "a/1", 10);
	createFile(folder + "a/deep/deeper/2", 200);
	createFile(folder + "b/3", 3000);

	CThreadPool pool{ 2, "Folder size test pool" };
	const CFolderSizeScan scan{ { folder + "a", folder + "b", folder + "empty" }, pool };
	REQUIRE(finishesInTime(scan));
	CHECK(scan.complete());
	CHECK(scan.sizesSoFar() == std::vector<uint64_t>{ 210, 3000, 0 });
}

TEST_CASE("Folder sizes: a scan cancelled before its turn is not waited for and lists nothing", "[foldersizes]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createFile(dir.filePath("file"), 10);

	std::promise<void> release;
	CThreadPool pool{ 1, "Folder size test pool" };
	pool.enqueue([released = release.get_future().share()] { released.wait(); });
	CFolderSizeScan cancelled{ { dir.path() }, pool };
	const CFolderSizeScan next{ { dir.path() }, pool };
	cancelled.cancelAndWait(); // Returns while the pool is still busy
	CHECK(!cancelled.finished());

	release.set_value();
	CHECK(finishesInTime(next));
	CHECK(next.sizesSoFar() == std::vector<uint64_t>{ 10 });
	CHECK(finishesInTime(cancelled));
	CHECK(!cancelled.complete());
	CHECK(cancelled.sizesSoFar() == std::vector<uint64_t>{ 0 });
}

TEST_CASE("Folder sizes: cancelling a running scan waits for it to end", "[foldersizes]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createFile(dir.filePath("file"), 10);
	for (int i = 0; i < 300; ++i)
		REQUIRE(QDir{ dir.path() }.mkpath(QString::number(i)));

	CThreadPool pool{ 2, "Folder size test pool" };
	CFolderSizeScan scan{ { dir.path() }, pool };
	const auto deadline = std::chrono::steady_clock::now() + 10s;
	while (scan.sizesSoFar().front() == 0 && std::chrono::steady_clock::now() < deadline)
		std::this_thread::yield();
	REQUIRE(scan.sizesSoFar().front() == 10); // It has listed the first folder, so it is running

	scan.cancelAndWait();
	CHECK(scan.finished());
}

TEST_CASE("Folder sizes: the largest files and folders are merged and equal folders keep their order", "[foldersizes]")
{
	const FolderSizesSource source{
		.largestFiles = { { .name = "file 50", .size = 50 }, { .name = "file 7", .size = 7 }, { .name = "file 0", .size = 0 } },
		.files = 3,
		.subfolders = { "c", "a", "b", "d" }
	};
	const auto names = [&](const std::vector<uint64_t>& subfolderSizes, const size_t maxCount) {
		std::vector<QString> result;
		for (const SizedItem& item : largestItems(source, subfolderSizes, maxCount))
			result.push_back(item.name);
		return result;
	};

	CHECK(names({ 10, 10, 100, 0 }, 10) == std::vector<QString>{ "b", "file 50", "c", "a", "file 7", "d", "file 0" });
	CHECK(names({ 10, 10, 100, 0 }, 3) == std::vector<QString>{ "b", "file 50", "c" });
	CHECK(names({ 0, 0, 0, 0 }, 2) == std::vector<QString>{ "file 50", "file 7" });

	const std::vector<SizedItem> items = largestItems(source, { 0, 60, 0, 0 }, 2);
	CHECK(items == std::vector<SizedItem>{ { .name = "a", .size = 60, .isFolder = true }, { .name = "file 50", .size = 50 } });
}
