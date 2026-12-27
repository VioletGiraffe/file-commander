#include "filesystemhelpers/filestatistics.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "link_helpers.hpp" // test-utils
#include "threading/cthreadpool.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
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

// root/a.bin, root/sub/b.bin, root/sub/deeper/c.txt
void createTree(const QString& root)
{
	REQUIRE(QDir{ root }.mkpath(QStringLiteral("sub/deeper")));
	createFile(root + QStringLiteral("/a.bin"), 100);
	createFile(root + QStringLiteral("/sub/b.bin"), 300);
	createFile(root + QStringLiteral("/sub/deeper/c.txt"), 10);
}

// Polls the scan as the UI does
[[nodiscard]] bool finishesInTime(CFileStatisticsScan& scan)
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

TEST_CASE("calculateStatsFor's running occupied space ends at each path's total", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());
	REQUIRE(QDir{ dir.path() }.mkpath(QStringLiteral("other/deeper/deepest")));
	createFile(dir.filePath(QStringLiteral("other/deeper/deepest/d.bin")), 7);
	REQUIRE(QDir{ dir.path() }.mkpath(QStringLiteral("empty")));

	std::vector<QString> paths;
	for (const char* const name : { "sub", "a.bin", "missing", "other", "empty" })
		paths.push_back(dir.filePath(name));

	CThreadPool pool{ 2, "Statistics test pool" };
	std::vector<std::atomic<uint64_t>> occupiedSpaceByPath(paths.size());
	const FileStatistics stats = calculateStatsFor(paths, pool, 0, false, {}, occupiedSpaceByPath);
	CHECK(stats.occupiedSpace == 417);
	CHECK(std::vector<uint64_t>(occupiedSpaceByPath.begin(), occupiedSpaceByPath.end()) == std::vector<uint64_t>{ 310, 100, 0, 7, 0 });
}

TEST_CASE("calculateStatsFor counts a folder for the first of the paths that link to it", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	if (filesystemHasNoLinks(dir.path()))
	{
		WARN("This filesystem has no links: test skipped");
		return;
	}
	createTree(dir.path());

	const std::vector<QString> paths{ dir.filePath(QStringLiteral("link 1")), dir.filePath(QStringLiteral("link 2")) };
	for (const QString& link : paths)
		REQUIRE(createDirectoryLink(dir.filePath(QStringLiteral("sub")), link));

	CThreadPool pool{ 2, "Statistics test pool" };
	std::vector<std::atomic<uint64_t>> occupiedSpaceByPath(paths.size());
	CHECK(calculateStatsFor(paths, pool, 0, false, {}, occupiedSpaceByPath).occupiedSpace == 310);
	CHECK(occupiedSpaceByPath[0] == 310);
	CHECK(occupiedSpaceByPath[1] == 0);
}

TEST_CASE("calculateStatsFor reports up to the requested number of largest files", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	const auto largestFileSizes = [](const FileStatistics& stats) {
		std::vector<uint64_t> sizes;
		for (const CFileSystemObject& file : stats.largestFiles)
			sizes.push_back(file.size());
		return sizes;
	};

	struct Case
	{
		size_t count;
		std::vector<uint64_t> sizes;
	};

	CThreadPool pool{ 2, "Statistics test pool" };
	for (const auto& [count, sizes] : { Case{ 0, {} }, Case{ 2, { 300, 100 } }, Case{ 5, { 300, 100, 10 } } })
	{
		INFO(count);
		const FileStatistics stats = calculateStatsFor({ dir.path() }, pool, count);
		CHECK(stats.files == 3);
		CHECK(stats.occupiedSpace == 410);
		CHECK(largestFileSizes(stats) == sizes);
	}
}

TEST_CASE("calculateStatsFor reports a file passed as a path among the largest files", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	CThreadPool pool{ 2, "Statistics test pool" };
	const FileStatistics stats = calculateStatsFor({ dir.filePath(QStringLiteral("a.bin")), dir.filePath(QStringLiteral("sub")) }, pool, 5);
	CHECK(stats.files == 3);
	CHECK(stats.occupiedSpace == 410);
	REQUIRE(stats.largestFiles.size() == 3);
	CHECK(stats.largestFiles[1].fullName() == "a.bin");
}

TEST_CASE("calculateStatsFor reads no paths once aborted", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	CThreadPool pool{ 2, "Statistics test pool" };
	CHECK(calculateStatsFor({ dir.filePath(QStringLiteral("a.bin")), dir.filePath(QStringLiteral("sub")) }, pool, 5, true).empty());
}

TEST_CASE("calculateStatsFor completes when called from a task of its own pool while every worker is busy", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	// Declared before the pool: after a failed wait below, destroying the pool waits for the task that writes stats
	FileStatistics stats;
	// The task occupies the pool's only worker, so the calling thread must scan alone
	CThreadPool pool{ 1, "Statistics test pool" };
	auto scanned = pool.enqueueWithFuture([&] { stats = calculateStatsFor({ dir.path() }, pool, 0); });
	REQUIRE(scanned.wait_for(10s) == std::future_status::ready);
	CHECK(stats.files == 3);
	CHECK(stats.occupiedSpace == 410);
}

TEST_CASE("calculateStatsFor rethrows a throw from a scanning thread", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	CThreadPool pool{ 2, "Statistics test pool" };
	// The thread that takes sub throws: the other threads have no folder left and wait for sub to complete
	const auto throwInSub = [](const QString& folder) {
		if (folder.contains(QStringLiteral("/sub")))
			throw std::runtime_error{ "Test failure" };
	};
	auto scanned = std::async(std::launch::async, [&] { return calculateStatsFor({ dir.path() }, pool, 0, false, throwInSub); });
	REQUIRE(scanned.wait_for(10s) == std::future_status::ready);
	CHECK_THROWS_AS(scanned.get(), std::runtime_error);
}

TEST_CASE("CFileStatisticsScan finds what calculateStatsFor finds", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	CThreadPool pool{ 2, "Statistics test pool" };
	CFileStatisticsScan scan{ { dir.path() }, pool };
	REQUIRE(finishesInTime(scan));
	REQUIRE(scan.result().has_value());

	const FileStatistics& stats = scan.result()->stats;
	CHECK(stats.files == 3);
	CHECK(stats.folders == 3); // The root counts
	CHECK(stats.occupiedSpace == 410);
	CHECK(stats == calculateStatsFor({ dir.path() }, pool, CFileStatisticsScan::LargestFilesCount));
}

TEST_CASE("CFileStatisticsScan's current folder is one it scanned", "[filestatistics]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	createTree(dir.path());

	CThreadPool pool{ 2, "Statistics test pool" };
	CFileStatisticsScan scan{ { dir.path() }, pool };
	REQUIRE(finishesInTime(scan));

	const QString current = QFileInfo{ scan.currentFolder() }.canonicalFilePath();
	const QDir root{ dir.path() };
	CHECK((current == QFileInfo{ root.path() }.canonicalFilePath() || current == QFileInfo{ root.filePath(QStringLiteral("sub")) }.canonicalFilePath()
		|| current == QFileInfo{ root.filePath(QStringLiteral("sub/deeper")) }.canonicalFilePath()));
}
