#include "imagecells.h"


DISABLE_COMPILER_WARNINGS
#include <QColorSpace>
#include <QImage>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#ifdef _WIN32
#include <Windows.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>

namespace
{

// A cell is matched on a square grid of samples, fine enough for the edge of every eighth block
constexpr int cellSide = 8, cellArea = cellSide * cellSide;

// In samples; right and bottom are exclusive
struct SampleRect
{
	int left = 0, top = 0, right = 0, bottom = 0;

	[[nodiscard]] constexpr int area() const noexcept { return (right - left) * (bottom - top); }
	[[nodiscard]] constexpr bool contains(int x, int y) const noexcept { return x >= left && x < right && y >= top && y < bottom; }
};

// The part of the cell a glyph paints in the foreground colour
struct BlockGlyph
{
	const char* text;
	SampleRect covered;
	SampleRect alsoCovered = {};

	[[nodiscard]] constexpr int coveredArea() const noexcept { return covered.area() + alsoCovered.area(); }
	[[nodiscard]] constexpr bool covers(int x, int y) const noexcept { return covered.contains(x, y) || alsoCovered.contains(x, y); }
};

// One glyph for each way to divide a cell: the opposite glyph (▄ for ▀) is the same division with the colours swapped.
// The earlier glyph wins a tie, so a cell of one colour gets ▀.
constexpr BlockGlyph blockGlyphs[] = {
	{ "▀", { 0, 0, 8, 4 } },
	{ "▌", { 0, 0, 4, 8 } },
	// ImageGlyphs::Halves ends here
	{ "▁", { 0, 7, 8, 8 } },
	{ "▂", { 0, 6, 8, 8 } },
	{ "▃", { 0, 5, 8, 8 } },
	{ "▅", { 0, 3, 8, 8 } },
	{ "▆", { 0, 2, 8, 8 } },
	{ "▇", { 0, 1, 8, 8 } },
	{ "▏", { 0, 0, 1, 8 } },
	{ "▎", { 0, 0, 2, 8 } },
	{ "▍", { 0, 0, 3, 8 } },
	{ "▋", { 0, 0, 5, 8 } },
	{ "▊", { 0, 0, 6, 8 } },
	{ "▉", { 0, 0, 7, 8 } },
	{ "▘", { 0, 0, 4, 4 } },
	{ "▝", { 4, 0, 8, 4 } },
	{ "▖", { 0, 4, 4, 8 } },
	{ "▗", { 4, 4, 8, 8 } },
	{ "▚", { 0, 0, 4, 4 }, { 4, 4, 8, 8 } },
};
constexpr size_t halfGlyphCount = 2;

// A colour in linear light or in OKLab
struct Vec3
{
	float x = 0.0f, y = 0.0f, z = 0.0f;

	[[nodiscard]] friend constexpr Vec3 operator+(Vec3 a, Vec3 b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	[[nodiscard]] friend constexpr Vec3 operator-(Vec3 a, Vec3 b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	[[nodiscard]] friend constexpr Vec3 operator*(Vec3 a, float factor) noexcept { return { a.x * factor, a.y * factor, a.z * factor }; }
	[[nodiscard]] constexpr float squaredLength() const noexcept { return x * x + y * y + z * z; }
};

[[nodiscard]] Vec3 linearFromSrgb(const QRgb color)
{
	static const std::array<float, 256> linearFromByte = [] {
		std::array<float, 256> table;
		for (size_t i = 0; i < table.size(); ++i)
		{
			const float encoded = (float)i / 255.0f;
			table[i] = encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
		}
		return table;
	}();
	return { linearFromByte[(size_t)qRed(color)], linearFromByte[(size_t)qGreen(color)], linearFromByte[(size_t)qBlue(color)] };
}

[[nodiscard]] QRgb srgbFromLinear(const Vec3 linear)
{
	const auto byte = [](const float value) {
		const float encoded = value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
		return (int)std::lround(encoded * 255.0f);
	};
	return qRgb(byte(linear.x), byte(linear.y), byte(linear.z));
}

// Distances in OKLab approximate how different two colours look: https://bottosson.github.io/posts/oklab/
[[nodiscard]] Vec3 oklabFromLinear(const Vec3 rgb)
{
	const float l = std::cbrt(0.4122214708f * rgb.x + 0.5363325363f * rgb.y + 0.0514459929f * rgb.z);
	const float m = std::cbrt(0.2119034982f * rgb.x + 0.6806995451f * rgb.y + 0.1073969566f * rgb.z);
	const float s = std::cbrt(0.0883024619f * rgb.x + 0.2817188376f * rgb.y + 0.6299787005f * rgb.z);
	return {
		0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
		1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
		0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s
	};
}

[[nodiscard]] QRgb compositedOver(const QRgb background, const QRgb premultiplied)
{
	const int transparency = 255 - qAlpha(premultiplied);
	const auto channel = [transparency](const int pixel, const int back) { return pixel + (back * transparency + 127) / 255; };
	return qRgb(channel(qRed(premultiplied), qRed(background)), channel(qGreen(premultiplied), qGreen(background)), channel(qBlue(premultiplied), qBlue(background)));
}

// The pixels one sample covers along an axis: at most two, as the axis has at least as many samples as pixels
struct AxisSample
{
	int pixel;
	float nextPixelShare; // 0 when the sample lies within one pixel
};

// Requires samples >= pixels
[[nodiscard]] std::vector<AxisSample> axisSamples(const int pixels, const int samples)
{
	std::vector<AxisSample> result;
	result.reserve((size_t)samples);
	for (int i = 0; i < samples; ++i)
	{
		// In units of 1/samples of a pixel
		const int64_t start = (int64_t)i * pixels, end = start + pixels;
		const int pixel = (int)(start / samples);
		const int64_t inNextPixel = std::max<int64_t>(end - ((int64_t)pixel + 1) * samples, 0);
		result.push_back({ pixel, (float)inNextPixel / (float)pixels });
	}
	return result;
}

// The image in sRGB, as premultiplied ARGB32, at most maxSize on each axis. Null on failure.
// Never enlarged: Qt's smooth enlarging would blur the pixels of a small image into each other.
[[nodiscard]] QImage shrunkImage(const QImage& image, const QSize maxSize)
{
	QImage result = image;
	if (const QSize size = image.size().boundedTo(maxSize); size != image.size())
	{
		result = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		result.setColorSpace(image.colorSpace()); // QImage::scaled() does not document keeping it
	}
	// Changes nothing without a colour space: the image is then taken as sRGB
	result.convertToColorSpace(QColorSpace::SRgb, QImage::Format_ARGB32_Premultiplied);
	result.convertTo(QImage::Format_ARGB32_Premultiplied);
	return result;
}

// Reads an image, in linear light, at the samples of the cells it is shown in
class ImageSampler
{
public:
	// Requires a premultiplied ARGB32 image with no more pixels on an axis than samples
	ImageSampler(const QImage& image, QSize samples, QRgb background);

	// Below the image: the background
	[[nodiscard]] Vec3 sample(int x, int y) const;

private:
	std::vector<Vec3> _pixels;
	const size_t _width;
	const std::vector<AxisSample> _across, _down;
	const Vec3 _background;
};

ImageSampler::ImageSampler(const QImage& image, const QSize samples, const QRgb background) :
	_width{ (size_t)image.width() },
	_across{ axisSamples(image.width(), samples.width()) },
	_down{ axisSamples(image.height(), samples.height()) },
	_background{ linearFromSrgb(background) }
{
	_pixels.reserve(_width * (size_t)image.height());
	for (int y = 0; y < image.height(); ++y)
	{
		for (const QRgb pixel : std::span{ reinterpret_cast<const QRgb*>(image.constScanLine(y)), _width })
			_pixels.push_back(linearFromSrgb(compositedOver(background, pixel)));
	}
}

Vec3 ImageSampler::sample(const int x, const int y) const
{
	if ((size_t)y >= _down.size())
		return _background;

	// Two equal colours mix to exactly the same colour
	const auto mixed = [](const Vec3 a, const Vec3 b, const float shareOfB) { return a + (b - a) * shareOfB; };
	const AxisSample across = _across[(size_t)x], down = _down[(size_t)y];
	const auto inRow = [&](const int row) {
		const Vec3* const pixel = &_pixels[(size_t)row * _width + (size_t)across.pixel];
		return across.nextPixelShare > 0.0f ? mixed(pixel[0], pixel[1], across.nextPixelShare) : pixel[0];
	};
	return down.nextPixelShare > 0.0f ? mixed(inRow(down.pixel), inRow(down.pixel + 1), down.nextPixelShare) : inRow(down.pixel);
}

using CellSamples = std::array<Vec3, cellArea>; // In linear light, row by row

// The glyph whose two parts are each closest to a single colour, by the squared OKLab distance from the part's mean
[[nodiscard]] const BlockGlyph& closestGlyph(const CellSamples& samples, const std::span<const BlockGlyph> glyphs)
{
	// Sums of the samples above and to the left of each grid corner.
	// Relative to the first sample: a cell of one colour then sums to exactly 0 everywhere, a tie between all glyphs.
	Vec3 sums[cellSide + 1][cellSide + 1];
	const Vec3 origin = oklabFromLinear(samples[0]);
	for (int y = 0; y < cellSide; ++y)
	{
		Vec3 rowSum;
		for (int x = 0; x < cellSide; ++x)
		{
			rowSum = rowSum + (oklabFromLinear(samples[(size_t)(y * cellSide + x)]) - origin);
			sums[y + 1][x + 1] = sums[y][x + 1] + rowSum;
		}
	}
	const auto sumIn = [&sums](const SampleRect& rect) {
		return sums[rect.bottom][rect.right] - sums[rect.top][rect.right] - sums[rect.bottom][rect.left] + sums[rect.top][rect.left];
	};

	const BlockGlyph* closest = nullptr;
	float highestScore = 0.0f;
	for (const BlockGlyph& glyph : glyphs)
	{
		const Vec3 covered = sumIn(glyph.covered) + sumIn(glyph.alsoCovered), rest = sums[cellSide][cellSide] - covered;
		const int coveredArea = glyph.coveredArea();
		// The squared error is the same constant minus this for every glyph
		const float score = covered.squaredLength() / (float)coveredArea + rest.squaredLength() / (float)(cellArea - coveredArea);
		if (!closest || score > highestScore)
		{
			closest = &glyph;
			highestScore = score;
		}
	}
	return *closest;
}

[[nodiscard]] ImageCell closestCell(const CellSamples& samples, const std::span<const BlockGlyph> glyphs)
{
	const BlockGlyph& glyph = closestGlyph(samples, glyphs);
	Vec3 foreground, background;
	for (int y = 0; y < cellSide; ++y)
	{
		for (int x = 0; x < cellSide; ++x)
		{
			Vec3& part = glyph.covers(x, y) ? foreground : background;
			part = part + samples[(size_t)(y * cellSide + x)];
		}
	}
	const int coveredArea = glyph.coveredArea();
	return { glyph.text, srgbFromLinear(foreground * (1.0f / (float)coveredArea)), srgbFromLinear(background * (1.0f / (float)(cellArea - coveredArea))) };
}

} // namespace

ImageGlyphs imageGlyphsForTerminal()
{
#ifdef _WIN32
	// Under any other terminal, the console window is a stand-in of class PseudoConsoleWindow. Neither class name is documented.
	wchar_t className[64] = {};
	if (const HWND window = ::GetConsoleWindow(); window && ::GetClassNameW(window, className, (int)std::size(className)) > 0 && std::wstring_view{ className } == L"ConsoleWindowClass")
		return ImageGlyphs::Halves;
#endif
	return ImageGlyphs::AllBlocks;
}

ImageCells imageCells(const QImage& image, const int maxColumns, const int maxRows, const QRgb background, const ImageGlyphs glyphs)
{
	if (image.isNull() || maxColumns <= 0 || maxRows <= 0)
		return {};

	const double scale = std::min({ 1.0, (double)maxColumns / image.width(), (double)(maxRows * 2) / image.height() });
	const int columns = std::max((int)std::lround(image.width() * scale), 1), halfRows = std::max((int)std::lround(image.height() * scale), 1);

	const QSize sampleCount{ columns * cellSide, halfRows * (cellSide / 2) };
	const QImage shrunk = shrunkImage(image, sampleCount);
	if (shrunk.isNull())
		return {};

	ImageCells result{ .columns = columns, .rows = (halfRows + 1) / 2, .cells = {} };
	result.cells.reserve((size_t)result.columns * (size_t)result.rows);
	const ImageSampler sampler{ shrunk, sampleCount, background };
	const std::span<const BlockGlyph> usableGlyphs = std::span{ blockGlyphs }.first(glyphs == ImageGlyphs::Halves ? halfGlyphCount : std::size(blockGlyphs));
	for (int row = 0; row < result.rows; ++row)
	{
		for (int column = 0; column < result.columns; ++column)
		{
			CellSamples samples;
			for (int y = 0; y < cellSide; ++y)
			{
				for (int x = 0; x < cellSide; ++x)
					samples[(size_t)(y * cellSide + x)] = sampler.sample(column * cellSide + x, row * cellSide + y);
			}
			result.cells.push_back(closestCell(samples, usableGlyphs));
		}
	}
	return result;
}
