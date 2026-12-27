#include "imageloader.h"


// Submodule includes
#include "qtcore_helpers/catch_qt.hpp"


DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <optional>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace
{

// Images of different widths tell the results apart
class ImageFiles
{
public:
	static constexpr int largeWidth = 4000;

	[[nodiscard]] QString create(const int width, const int height = 100) const
	{
		QImage image{ width, height, QImage::Format_RGB32 };
		image.fill(Qt::red);
		const QString path = _dir.filePath(QStringLiteral("%1.png").arg(width));
		REQUIRE(image.save(path));
		return path;
	}

	// Still being read while a test makes its next requests, if their files exist already
	[[nodiscard]] QString createLarge() const { return create(largeWidth, 3000); }

	[[nodiscard]] QString missing() const { return _dir.filePath(QStringLiteral("missing.png")); }

private:
	QTemporaryDir _dir;
};

constexpr int client1 = 1, client2 = 2, client3 = 3; // Their addresses are the clients

[[nodiscard]] ImagePlace glyphPlace()
{
	return { .columns = 20, .rows = 10, .background = qRgb(0, 0, 0), .glyphs = ImageGlyphs::AllBlocks, .sixelCellSize = {} };
}

[[nodiscard]] CImageLoader::Request requestFor(const QString& path, const ImagePlace& place = glyphPlace())
{
	return { .path = path, .image = {}, .place = place };
}

[[nodiscard]] std::optional<CImageLoader::Result> waitForResult(CImageLoader& loader, const void* const client, const std::chrono::milliseconds timeout = 10s)
{
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	do
	{
		if (auto result = loader.takeResult(client))
			return result;
		std::this_thread::sleep_for(1ms);
	} while (std::chrono::steady_clock::now() < deadline);
	return std::nullopt;
}

[[nodiscard]] int widthOf(const std::optional<CImageLoader::Result>& result)
{
	REQUIRE(result);
	REQUIRE(result->file);
	return result->file->image.width();
}

} // namespace

TEST_CASE("Image loader: a file is read and its picture made in glyphs", "[imageloader]")
{
	const ImageFiles files;
	CImageLoader loader;
	loader.request(&client1, requestFor(files.create(200)));
	const auto result = waitForResult(loader, &client1);
	CHECK(widthOf(result) == 200);
	CHECK(result->file->format == "png");
	CHECK(result->picture.sixel.isEmpty());
	CHECK(result->picture.cells.columns == 20);
	CHECK(result->picture.cells.rows == 5);
	CHECK(result->picture.cells.cells.size() == 100);
	CHECK_FALSE(loader.takeResult(&client1)); // Given once
}

TEST_CASE("Image loader: a shrunk image gets a Sixel picture on a terminal with Sixel and one that fits stays in glyphs", "[imageloader]")
{
	const ImageFiles files;
	const QString path = files.create(200);
	ImagePlace place = glyphPlace();
	place.sixelCellSize = { 10, 20 };
	CImageLoader loader;

	loader.request(&client1, requestFor(path, place));
	const auto shrunk = waitForResult(loader, &client1);
	REQUIRE(shrunk);
	CHECK(shrunk->picture.sixel.startsWith("\x1BP0;1;0q\"1;1;200;100#"));
	CHECK(shrunk->picture.cells.columns == 20);
	CHECK(shrunk->picture.cells.rows == 5);

	place.columns = 200;
	place.rows = 50;
	loader.request(&client1, requestFor(path, place));
	const auto fitting = waitForResult(loader, &client1);
	REQUIRE(fitting);
	CHECK(fitting->picture.sixel.isEmpty());
	CHECK(fitting->picture.cells.cells.size() == 200 * 50);
}

TEST_CASE("Image loader: a picture is made of an image already read", "[imageloader]")
{
	QImage image{ 40, 40, QImage::Format_RGB32 };
	image.fill(Qt::red);
	CImageLoader loader;
	loader.request(&client1, { .path = {}, .image = image, .place = glyphPlace() });
	const auto result = waitForResult(loader, &client1);
	REQUIRE(result);
	CHECK_FALSE(result->file);
	CHECK(result->picture.cells.columns == 20);
}

TEST_CASE("Image loader: a client gets the result of its last request only", "[imageloader]")
{
	const ImageFiles files;
	const QString first = files.create(101), second = files.create(102), last = files.create(103);
	CImageLoader loader;
	loader.request(&client1, requestFor(first)); // Being read when the others come
	loader.request(&client1, requestFor(second));
	loader.request(&client1, requestFor(last));
	CHECK(widthOf(waitForResult(loader, &client1)) == 103);
	CHECK_FALSE(waitForResult(loader, &client1, 100ms));
}

TEST_CASE("Image loader: every client gets its own result; of those waiting the newest first", "[imageloader]")
{
	const ImageFiles files;
	const QString first = files.createLarge(), second = files.create(102), last = files.create(103);
	CImageLoader loader;
	loader.request(&client1, requestFor(first)); // Being read when the others come
	loader.request(&client2, requestFor(second));
	loader.request(&client3, requestFor(last));

	std::vector<int> widths;
	const auto deadline = std::chrono::steady_clock::now() + 10s;
	while (widths.size() < 3 && std::chrono::steady_clock::now() < deadline)
	{
		// In the order served: with client2 before client3, its result could be taken first when both finish between two calls
		for (const int* const client : { &client1, &client3, &client2 })
		{
			if (const auto result = loader.takeResult(client))
				widths.push_back(widthOf(result));
		}
	}
	CHECK(widths == std::vector{ ImageFiles::largeWidth, 103, 102 });
}

TEST_CASE("Image loader: a cancelled request gives no result and does not hold up the next", "[imageloader]")
{
	const ImageFiles files;
	const QString first = files.createLarge(), second = files.create(102), last = files.create(103);
	CImageLoader loader;
	loader.request(&client1, requestFor(first));
	loader.request(&client2, requestFor(second));
	loader.cancel(&client1); // Being read
	loader.request(&client3, requestFor(last));
	loader.cancel(&client2); // Waiting
	CHECK(widthOf(waitForResult(loader, &client3)) == 103);
	CHECK_FALSE(waitForResult(loader, &client1, 100ms));
	CHECK_FALSE(loader.takeResult(&client2));

	// Made, but not taken yet
	loader.request(&client1, requestFor(files.create(104)));
	loader.request(&client2, requestFor(files.create(105)));
	CHECK(widthOf(waitForResult(loader, &client2)) == 105);
	loader.cancel(&client1);
	CHECK_FALSE(loader.takeResult(&client1));
}

TEST_CASE("Image loader: a file that cannot be read gives the reason and no picture", "[imageloader]")
{
	const ImageFiles files;
	CImageLoader loader;
	loader.request(&client1, requestFor(files.missing()));
	const auto result = waitForResult(loader, &client1);
	REQUIRE(result);
	REQUIRE(result->file);
	CHECK(result->file->image.isNull());
	CHECK_FALSE(result->file->errorText.isEmpty());
	CHECK(result->picture.cells.columns == 0);
}

TEST_CASE("Image loader: stopping drops every request", "[imageloader]")
{
	const ImageFiles files;
	const QString first = files.createLarge(), second = files.create(102);
	CImageLoader loader;
	loader.request(&client1, requestFor(first)); // Being read when the loader stops
	loader.request(&client2, requestFor(second));
	loader.stop();
	CHECK_FALSE(waitForResult(loader, &client1, 100ms));
	CHECK_FALSE(loader.takeResult(&client2));
}
