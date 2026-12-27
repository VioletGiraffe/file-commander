#include "cfilesystemobject.h"
#include "pluginengine/cthumbnailprovider.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils

#include <QFile>
#include <QIcon>
#include <QImage>
#include <QString>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <functional>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {

// Of a type no thumbnailer supports. Windows answers for it at once, the other systems after trying.
CFileSystemObject fileWithoutThumbnail(const QTemporaryDir& dir)
{
	QFile file{ dir.filePath(QStringLiteral("file.fc-no-thumbnail")) };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write("x") == 1);
	file.close();
	return CFileSystemObject{ file.fileName() };
}

// Delivers as the main window's timer does
bool deliversInTime(CThumbnailProvider& provider, const std::function<bool()>& done)
{
	const auto deadline = std::chrono::steady_clock::now() + 30s;
	while (!done())
	{
		if (std::chrono::steady_clock::now() > deadline)
			return false;
		provider.uiThreadTimerTick();
		std::this_thread::sleep_for(1ms);
	}
	return true;
}

}

TEST_CASE("Thumbnail provider: every callback is called once and gets a null icon for a file without a thumbnail", "[thumbnailprovider]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());
	const CFileSystemObject file = fileWithoutThumbnail(dir);

	CThumbnailProvider provider;
	int calls = 0, thumbnails = 0;
	const auto count = [&](const QIcon& thumbnail) {
		++calls;
		thumbnails += thumbnail.isNull() ? 0 : 1;
	};
	provider.requestThumbnail(file, 64, count);
	provider.requestThumbnail(file, 64, count);
	CHECK(deliversInTime(provider, [&] { return calls >= 2; }));

	provider.requestThumbnail(file, 64, count);
	CHECK(deliversInTime(provider, [&] { return calls >= 3; }));
	provider.uiThreadTimerTick();
	CHECK(calls == 3);
	CHECK(thumbnails == 0);
}

TEST_CASE("Thumbnail provider: a folder is answered at once", "[thumbnailprovider]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());

	CThumbnailProvider provider;
	bool called = false;
	provider.requestThumbnail(CFileSystemObject{ dir.path() }, 64, [&called](const QIcon& thumbnail) { called = thumbnail.isNull(); });
	CHECK(called);
}

// Elsewhere, a thumbnail needs a thumbnailer, and failures are recorded in the user's thumbnail cache
#ifdef _WIN32
TEST_CASE("Thumbnail provider: a full queue drops no request with a callback and its thumbnail is cached", "[thumbnailprovider]")
{
	const QTemporaryDir dir;
	REQUIRE(dir.isValid());

	QImage image{ 200, 200, QImage::Format_RGB32 };
	image.fill(Qt::red);
	std::vector<CFileSystemObject> images;
	for (int i = 0; i < 10; ++i)
	{
		const QString path = dir.filePath(QStringLiteral("image") + QString::number(i) + QStringLiteral(".png"));
		REQUIRE(image.save(path));
		images.emplace_back(path);
	}

	CThumbnailProvider provider;
	int thumbnails = 0;
	for (const CFileSystemObject& file : images)
		provider.requestThumbnail(file, 64, [&thumbnails](const QIcon& thumbnail) { thumbnails += thumbnail.isNull() ? 0 : 1; });

	// The newer requests push the older ones out of the queue
	for (int i = 0; i < 400; ++i)
	{
		QFile file{ dir.filePath(QString::number(i) + QStringLiteral(".png")) };
		REQUIRE(file.open(QFile::WriteOnly));
		file.close();
		provider.requestThumbnail(CFileSystemObject{ file.fileName() }, 64);
	}

	CHECK(deliversInTime(provider, [&] { return thumbnails >= 10; }));
	for (const CFileSystemObject& file : images)
		CHECK(!provider.cachedThumbnail(file, 64).isNull());

	// Answered from the cache at once
	provider.requestThumbnail(images.front(), 64, [&thumbnails](const QIcon& thumbnail) { thumbnails += thumbnail.isNull() ? 0 : 1; });
	CHECK(thumbnails == 11);
}
#endif
