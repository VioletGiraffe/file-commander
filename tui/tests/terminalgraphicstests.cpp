#include "sixelimage.h"
#include "terminalgraphics.h"


// Submodule includes
#include "qtcore_helpers/catch_qt.hpp"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QImage>
#include <QRegularExpression>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>

namespace
{

constexpr QRgb unpainted = qRgba(0, 0, 0, 0);
const std::atomic<bool> notCancelled{ false };

// Draws a Sixel sequence as a terminal does. Null unless it is one whole sequence.
[[nodiscard]] QImage drawnSixel(const QByteArray& sequence)
{
	static const QRegularExpression whole{ QStringLiteral("^\\x1BP0;1;0q\"1;1;(\\d+);(\\d+)([#;0-9!?-~$-]*)\\x1B\\\\$") };
	static const QRegularExpression part{ QStringLiteral("#(\\d+)(?:;2;(\\d+);(\\d+);(\\d+))?|(?:!(\\d+))?([?-~])|([$-])") };
	const QRegularExpressionMatch match = whole.match(QString::fromLatin1(sequence));
	if (!match.hasMatch())
		return {};

	QImage image{ match.captured(1).toInt(), match.captured(2).toInt(), QImage::Format_ARGB32 };
	image.fill(unpainted);
	std::map<int, QRgb> palette;
	QRgb color = unpainted;
	int x = 0, top = 0;
	for (auto parts = part.globalMatch(match.captured(3)); parts.hasNext();)
	{
		const QRegularExpressionMatch next = parts.next();
		if (next.hasCaptured(1))
		{
			const auto channel = [&next](const int group) { return (int)std::lround(next.captured(group).toInt() * 2.55); };
			if (next.hasCaptured(2))
				palette[next.captured(1).toInt()] = qRgb(channel(2), channel(3), channel(4));
			color = palette.at(next.captured(1).toInt());
		}
		else if (next.hasCaptured(7))
		{
			x = 0;
			top += next.captured(7) == QStringLiteral("-") ? 6 : 0;
		}
		else
		{
			const int bits = next.captured(6).front().unicode() - '?';
			for (const int end = x + (next.hasCaptured(5) ? next.captured(5).toInt() : 1); x < end; ++x)
			{
				for (int bit = 0; bit < 6; ++bit)
				{
					if (!(bits & (1 << bit)))
						continue;
					REQUIRE(image.valid(x, top + bit));
					image.setPixel(x, top + bit, color);
				}
			}
		}
	}
	return image;
}

[[nodiscard]] int largestChannelDifference(const QRgb a, const QRgb b)
{
	return std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) });
}

} // namespace

TEST_CASE("Terminal graphics: Sixel and the cell size are read from the terminal's answers", "[terminalgraphics]")
{
	// Windows Terminal's form: the cell's height comes before its width
	const auto graphics = terminalGraphicsFrom("\x1B[6;20;10t\x1B[?61;4;6;7;14;21;22;23;24;28;32;42c");
	REQUIRE(graphics);
	CHECK(graphics->sixel);
	CHECK(graphics->cellSize == QSize{ 10, 20 });

	// No answer to the cell size
	const auto withoutSize = terminalGraphicsFrom("\x1B[?62;4;22c");
	REQUIRE(withoutSize);
	CHECK(withoutSize->sixel);
	CHECK(withoutSize->cellSize.isEmpty());

	// Keys pressed meanwhile
	const auto amongKeys = terminalGraphicsFrom("ab\x1B[A\x1B[6;33;14tc\x1B[?64;1;4c");
	REQUIRE(amongKeys);
	CHECK(amongKeys->sixel);
	CHECK(amongKeys->cellSize == QSize{ 14, 33 });
}

TEST_CASE("Terminal graphics: 4 is Sixel only among the attributes after the terminal's class", "[terminalgraphics]")
{
	for (const char* const answer : { "\x1B[?62;22c", "\x1B[?1;2c", "\x1B[?6c", "\x1B[?4;6c", "\x1B[?62;14;24;42c" })
	{
		INFO(QByteArray{ answer }.mid(1).toStdString());
		const auto graphics = terminalGraphicsFrom(answer);
		REQUIRE(graphics);
		CHECK_FALSE(graphics->sixel);
	}
}

TEST_CASE("Terminal graphics: there is no result until the last answer is complete", "[terminalgraphics]")
{
	const QByteArray answers = "\x1B[6;20;10t\x1B[?62;4;22c";
	for (qsizetype length = 0; length < answers.size(); ++length)
		CHECK_FALSE(terminalGraphicsFrom(answers.first(length)));
	CHECK(terminalGraphicsFrom(answers));
}

TEST_CASE("Sixel image: a picture of few colours is drawn exactly but for Sixel's rounding to percent", "[sixelimage]")
{
	QImage image{ 50, 40, QImage::Format_RGB32 };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, qRgb(x / 10 * 60, y / 8 * 60, (x / 10 + y / 8) % 2 * 200));
	}

	const QImage drawn = drawnSixel(sixelImage(image, image.size(), qRgb(1, 2, 3), notCancelled));
	REQUIRE(drawn.size() == image.size());
	int largestDifference = 0;
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
		{
			REQUIRE(qAlpha(drawn.pixel(x, y)) == 255);
			largestDifference = std::max(largestDifference, largestChannelDifference(drawn.pixel(x, y), image.pixel(x, y)));
		}
	}
	CHECK(largestDifference <= 2);
}

TEST_CASE("Sixel image: a picture of many colours keeps its colours on average", "[sixelimage]")
{
	QImage image{ 256, 256, QImage::Format_RGB32 };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, qRgb(x, y, (x + y) / 2));
	}

	const QImage drawn = drawnSixel(sixelImage(image, image.size(), qRgb(0, 0, 0), notCancelled));
	REQUIRE(drawn.size() == image.size());
	for (int top = 0; top < 256; top += 16)
	{
		for (int left = 0; left < 256; left += 16)
		{
			int red = 0, green = 0, blue = 0;
			for (int y = top; y < top + 16; ++y)
			{
				for (int x = left; x < left + 16; ++x)
				{
					const QRgb was = image.pixel(x, y), is = drawn.pixel(x, y);
					REQUIRE(qAlpha(is) == 255);
					REQUIRE(largestChannelDifference(was, is) < 48);
					red += qRed(is) - qRed(was);
					green += qGreen(is) - qGreen(was);
					blue += qBlue(is) - qBlue(was);
				}
			}
			INFO(left << ", " << top);
			CHECK(std::max({ std::abs(red), std::abs(green), std::abs(blue) }) < 4 * 16 * 16);
		}
	}
}

TEST_CASE("Sixel image: large flat areas keep their colour among many others", "[sixelimage]")
{
	// Two flat areas of nearly the same colour, below a band of 8192 colours
	const QRgb flat1 = qRgb(243, 243, 243), flat2 = qRgb(240, 240, 240);
	QImage image{ 256, 96, QImage::Format_RGB32 };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, y < 32 ? qRgb(x, y * 8, 255 - x) : x < 128 ? flat1 : flat2);
	}

	const QImage drawn = drawnSixel(sixelImage(image, image.size(), qRgb(0, 0, 0), notCancelled));
	REQUIRE(drawn.size() == image.size());
	int largestDifference = 0;
	for (int y = 32; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			largestDifference = std::max(largestDifference, largestChannelDifference(drawn.pixel(x, y), image.pixel(x, y)));
	}
	CHECK(largestDifference <= 2); // Sixel's rounding to percent
}

TEST_CASE("Sixel image: an image of another shape is centred on the background", "[sixelimage]")
{
	const QRgb background = qRgb(0, 0, 255);
	QImage image{ 200, 100, QImage::Format_RGB32 };
	image.fill(qRgb(255, 0, 0));

	// 100 by 50, between bands of 10 rows
	const QImage drawn = drawnSixel(sixelImage(image, { 100, 70 }, background, notCancelled));
	REQUIRE(drawn.size() == QSize{ 100, 70 });
	for (int y = 0; y < drawn.height(); ++y)
	{
		INFO(y);
		for (const int x : { 0, 50, 99 })
			CHECK(drawn.pixel(x, y) == (y >= 10 && y < 60 ? qRgb(255, 0, 0) : background));
	}
}

TEST_CASE("Sixel image: the background shows through transparent pixels", "[sixelimage]")
{
	QImage image{ 20, 20, QImage::Format_ARGB32 };
	image.fill(qRgba(255, 0, 0, 0));
	const QImage drawn = drawnSixel(sixelImage(image, image.size(), qRgb(0, 255, 0), notCancelled));
	REQUIRE(drawn.size() == image.size());
	CHECK(drawn.pixel(0, 0) == qRgb(0, 255, 0));
	CHECK(drawn.pixel(19, 19) == qRgb(0, 255, 0));
}

TEST_CASE("Sixel image: nothing without an image", "[sixelimage]")
{
	CHECK(sixelImage({}, { 10, 10 }, qRgb(0, 0, 0), notCancelled).isEmpty());
}
