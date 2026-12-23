#include "imagecells.h"


// Submodule includes
#include "qtcore_helpers/catch_qt.hpp"


DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

namespace
{

constexpr QRgb black = qRgb(0, 0, 0), white = qRgb(255, 255, 255);

// The single cell of an image made of 8 x 8 blocks, each in colorAt(column, row)
template <typename ColorAt>
[[nodiscard]] ImageCell cellOfBlocks(const ImageGlyphs glyphs, ColorAt&& colorAt)
{
	QImage image{ 8, 16, QImage::Format_RGB32 }; // The shape of a cell
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, colorAt(x, y / 2));
	}
	const ImageCells result = imageCells(image, 1, 1, black, glyphs);
	REQUIRE(result.columns == 1);
	REQUIRE(result.rows == 1);
	REQUIRE(result.cells.size() == 1);
	return result.cells.front();
}

void checkCell(const ImageCell& cell, const QChar glyph, const QRgb foreground, const QRgb background)
{
	CHECK(QString::fromUtf8(cell.glyph) == QString{ glyph });
	CHECK(cell.foreground == foreground);
	CHECK(cell.background == background);
}

// The glyph is found for a white shape on black and for the same shape in black on white
template <typename IsCovered>
void checkShape(const QChar glyph, IsCovered&& isCovered)
{
	INFO(QString{ glyph });
	checkCell(cellOfBlocks(ImageGlyphs::AllBlocks, [&](int x, int y) { return isCovered(x, y) ? white : black; }), glyph, white, black);
	checkCell(cellOfBlocks(ImageGlyphs::AllBlocks, [&](int x, int y) { return isCovered(x, y) ? black : white; }), glyph, black, white);
}

} // namespace

TEST_CASE("Image cells: a shape that a block glyph matches gets that glyph and its two colours", "[imagecells]")
{
	// Unicode orders the lower blocks from one eighth up to the full block, and the left blocks from the full block down to one eighth
	for (int eighths = 1; eighths < 8; ++eighths)
	{
		if (eighths != 4) // ▄ is ▀ with the colours swapped
			checkShape(QChar{ 0x2580 + eighths }, [eighths](int, int y) { return y >= 8 - eighths; });
		checkShape(QChar{ 0x2590 - eighths }, [eighths](int x, int) { return x < eighths; });
	}
	checkShape(u'▀', [](int, int y) { return y < 4; });
	checkShape(u'▘', [](int x, int y) { return x < 4 && y < 4; });
	checkShape(u'▝', [](int x, int y) { return x >= 4 && y < 4; });
	checkShape(u'▖', [](int x, int y) { return x < 4 && y >= 4; });
	checkShape(u'▗', [](int x, int y) { return x >= 4 && y >= 4; });
	checkShape(u'▚', [](int x, int y) { return (x < 4) == (y < 4); });
}

TEST_CASE("Image cells: the reduced glyph set is limited to the upper and the left half block", "[imagecells]")
{
	const auto glyphFor = [](auto&& isWhite) {
		return QString::fromUtf8(cellOfBlocks(ImageGlyphs::Halves, [&](int x, int y) { return isWhite(x, y) ? white : black; }).glyph);
	};
	CHECK(glyphFor([](int x, int) { return x < 3; }) == QStringLiteral("▌"));
	CHECK(glyphFor([](int, int y) { return y < 3; }) == QStringLiteral("▀"));
}

TEST_CASE("Image cells: the division follows how different the colours look and not their RGB distance", "[imagecells]")
{
	// Left to right the blue differs by 60, an RGB distance of 60; top to bottom all channels by 25, a distance of 43 that looks larger
	const ImageCell cell = cellOfBlocks(ImageGlyphs::Halves, [](int x, int y) {
		const int gray = y < 4 ? 0 : 25;
		return qRgb(gray, gray, gray + (x < 4 ? 0 : 60));
	});
	CHECK(QString::fromUtf8(cell.glyph) == QStringLiteral("▀"));
}

TEST_CASE("Image cells: colours are averaged in linear light", "[imagecells]")
{
	const ImageCell cell = cellOfBlocks(ImageGlyphs::Halves, [](int x, int y) { return (x + y) % 2 == 0 ? white : black; });
	const QRgb halfTheLight = qRgb(188, 188, 188);
	CHECK(cell.foreground == halfTheLight);
	CHECK(cell.background == halfTheLight);
}

TEST_CASE("Image cells: an image that fits keeps its size and its exact pixels - two in a cell", "[imagecells]")
{
	QImage image{ 5, 3, QImage::Format_RGB32 };
	const auto colorAt = [](int x, int y) { return qRgb(40 * x + 7, 90 * y + 3, 255 - 50 * x); };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, colorAt(x, y));
	}

	const QRgb background = qRgb(10, 200, 30);
	const ImageCells result = imageCells(image, 80, 24, background, ImageGlyphs::AllBlocks);
	REQUIRE(result.columns == 5);
	REQUIRE(result.rows == 2);
	REQUIRE(result.cells.size() == 10);
	for (int x = 0; x < 5; ++x)
	{
		checkCell(result.cells[(size_t)x], u'▀', colorAt(x, 0), colorAt(x, 1));
		checkCell(result.cells[(size_t)x + 5], u'▀', colorAt(x, 2), background);
	}
}

TEST_CASE("Image cells: a cell of one colour gets the upper half block", "[imagecells]")
{
	QImage image{ 300, 200, QImage::Format_RGB32 };
	image.fill(qRgb(201, 77, 13));
	const ImageCells result = imageCells(image, 37, 40, black, ImageGlyphs::AllBlocks);
	REQUIRE(result.columns == 37);
	REQUIRE(result.rows == 13); // 200 * 37 / 300 = 24.7 half rows
	for (int x = 0; x < 37 * 12; ++x)
		checkCell(result.cells[(size_t)x], u'▀', qRgb(201, 77, 13), qRgb(201, 77, 13));
}

TEST_CASE("Image cells: an image with fewer pixels than the cells have samples is divided at the nearest eighth", "[imagecells]")
{
	// Three pixels over two cells: the first ends at two thirds of a cell
	QImage image{ 3, 3, QImage::Format_RGB32 };
	image.fill(white);
	for (int y = 0; y < image.height(); ++y)
		image.setPixel(0, y, black);

	const ImageCells result = imageCells(image, 2, 1, black, ImageGlyphs::AllBlocks);
	REQUIRE(result.columns == 2);
	REQUIRE(result.rows == 1);
	CHECK(QString::fromUtf8(result.cells[0].glyph) == QStringLiteral("▋"));
	CHECK(result.cells[0].foreground == black);
	checkCell(result.cells[1], u'▀', white, white);
}

TEST_CASE("Image cells: the background shows through transparent pixels", "[imagecells]")
{
	QImage image{ 1, 2, QImage::Format_ARGB32 };
	image.setPixel(0, 0, qRgba(255, 0, 0, 0));
	image.setPixel(0, 1, qRgba(255, 255, 255, 128));
	const QRgb background = qRgb(0, 100, 200);
	const ImageCells result = imageCells(image, 10, 10, background, ImageGlyphs::AllBlocks);
	REQUIRE(result.cells.size() == 1);
	checkCell(result.cells[0], u'▀', background, qRgb(128, 178, 228));
}

// 20 columns by 10 rows, row by row, of a gray image with 8 by 16 pixels to a cell
template <typename GrayAt>
[[nodiscard]] static std::vector<ImageCell> shrunkCells(GrayAt&& grayAt)
{
	QImage image{ 160, 160, QImage::Format_RGB32 };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, qRgb(grayAt(x, y), grayAt(x, y), grayAt(x, y)));
	}
	ImageCells result = imageCells(image, 20, 80, black, ImageGlyphs::AllBlocks);
	REQUIRE(result.columns == 20);
	REQUIRE(result.rows == 10);
	return std::move(result.cells);
}

TEST_CASE("Image cells: a clean edge in a shrunk image is sharpened and the flat areas beside it are not", "[imagecells]")
{
	const QRgb dark = qRgb(100, 100, 100), light = qRgb(150, 150, 150);
	const std::vector<ImageCell> cells = shrunkCells([](int x, int) { return x < 80 ? 100 : 150; }); // Between columns 9 and 10
	CHECK(qGray(cells[9].background) < 95);
	CHECK(qGray(cells[10].foreground) > 155);
	for (size_t column = 0; column < 8; ++column)
		checkCell(cells[column], u'▀', dark, dark);
	for (size_t column = 12; column < 20; ++column)
		checkCell(cells[column], u'▀', light, light);
}

TEST_CASE("Image cells: texture in a shrunk image is not sharpened", "[imagecells]")
{
	const std::vector<ImageCell> cells = shrunkCells([](int x, int) { return x % 8 < 4 ? 100 : 150; });
	for (size_t column = 1; column < 19; ++column) // The outer columns have too few neighbours to count as texture
		checkCell(cells[column], u'▌', qRgb(100, 100, 100), qRgb(150, 150, 150));
}

TEST_CASE("Image cells: a clean edge between two rows is sharpened too", "[imagecells]")
{
	const std::vector<ImageCell> cells = shrunkCells([](int, int y) { return y < 80 ? 100 : 150; }); // Between rows 4 and 5
	const ImageCell& above = cells[4 * 20 + 7], & below = cells[5 * 20 + 7];
	CHECK(std::min(qGray(above.foreground), qGray(above.background)) < 95);
	CHECK(std::max(qGray(below.foreground), qGray(below.background)) > 155);
}

TEST_CASE("Image cells: an edge is sharpened in an image that has texture elsewhere", "[imagecells]")
{
	const std::vector<ImageCell> cells = shrunkCells([](int x, int y) { return (y < 80 ? x % 8 < 4 : x < 80) ? 100 : 150; });
	for (size_t column = 1; column < 19; ++column)
		checkCell(cells[2 * 20 + column], u'▌', qRgb(100, 100, 100), qRgb(150, 150, 150));
	CHECK(qGray(cells[8 * 20 + 9].background) < 95);
	CHECK(qGray(cells[8 * 20 + 10].foreground) > 155);
}

TEST_CASE("Image cells: sharpening leaves an even gradient even", "[imagecells]")
{
	const std::vector<ImageCell> cells = shrunkCells([](int x, int) { return 40 + x; });
	for (int column = 1; column < 19; ++column) // The surroundings of the outer columns are cut off
	{
		INFO(column);
		const ImageCell& cell = cells[(size_t)column];
		CHECK(QString::fromUtf8(cell.glyph) == QStringLiteral("▌"));
		// The mean of each half's four pixels, rounded either way
		CHECK(std::abs(qGray(cell.foreground) * 2 - (2 * (40 + column * 8) + 3)) <= 1);
		CHECK(std::abs(qGray(cell.background) * 2 - (2 * (44 + column * 8) + 3)) <= 1);
	}
}

TEST_CASE("Image cells: an image shown at its full size is not sharpened", "[imagecells]")
{
	QImage image{ 2, 2, QImage::Format_RGB32 };
	image.fill(qRgb(100, 100, 100));
	image.setPixel(1, 0, qRgb(150, 150, 150));
	const ImageCells result = imageCells(image, 10, 10, black, ImageGlyphs::AllBlocks);
	REQUIRE(result.cells.size() == 2);
	checkCell(result.cells[1], u'▀', qRgb(150, 150, 150), qRgb(100, 100, 100));
}

TEST_CASE("Image cells: no cells without an image or without space", "[imagecells]")
{
	QImage image{ 4, 4, QImage::Format_RGB32 };
	image.fill(white);
	CHECK(imageCells({}, 10, 10, black, ImageGlyphs::AllBlocks).cells.empty());
	CHECK(imageCells(image, 0, 10, black, ImageGlyphs::AllBlocks).cells.empty());
	CHECK(imageCells(image, 10, 0, black, ImageGlyphs::AllBlocks).cells.empty());
}
