#include "sixelimage.h"
#include "rasterimage.h"


// Submodule includes
#include "container/flat_map.hpp"


#include <3rdparty/ankerl/unordered_dense.h>

DISABLE_COMPILER_WARNINGS
#include <QImage>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace
{

constexpr size_t maxColors = 256;

using Vec3 = std::array<float, 3>;

[[nodiscard]] float squaredDistance(const Vec3& a, const Vec3& b) noexcept
{
	const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return x * x + y * y + z * z;
}

// The channels scaled so that distances approximate how different two colours look
[[nodiscard]] Vec3 perceptual(const Vec3& srgb) noexcept
{
	return { srgb[0] * 0.55f, srgb[1] * 0.77f, srgb[2] * 0.33f };
}

// The image scaled to fit into the size, centred on the background, row by row. Empty when it cannot be converted.
[[nodiscard]] std::vector<QRgb> pictureOf(const QImage& image, const QSize size, const QRgb background)
{
	const QImage scaled = scaledInSrgb(image, image.size().scaled(size, Qt::KeepAspectRatio).expandedTo({ 1, 1 }));
	if (scaled.isNull())
		return {};

	std::vector<QRgb> picture((size_t)size.width() * (size_t)size.height(), background);
	const int left = (size.width() - scaled.width()) / 2, top = (size.height() - scaled.height()) / 2;
	for (int y = 0; y < scaled.height(); ++y)
	{
		const std::span line{ reinterpret_cast<const QRgb*>(scaled.constScanLine(y)), (size_t)scaled.width() };
		std::ranges::transform(line, picture.begin() + (ptrdiff_t)(top + y) * size.width() + left, [background](const QRgb pixel) { return compositedOver(background, pixel); });
	}
	return picture;
}

struct FlatColor
{
	QRgb color;
	uint32_t count; // Of its pixels in flat areas
};

// The colours of the picture's large flat areas, as in screenshots and drawings. A photo has few or none.
[[nodiscard]] std::vector<FlatColor> flatColors(const std::span<const QRgb> picture)
{
	constexpr ptrdiff_t shortestRun = 8;
	constexpr size_t maxFlatColors = maxColors / 2;
	ankerl::unordered_dense::map<QRgb, uint32_t> counts;
	for (auto runStart = picture.begin(); runStart != picture.end();)
	{
		const auto runEnd = std::find_if(runStart, picture.end(), [color = *runStart](const QRgb pixel) { return pixel != color; });
		if (runEnd - runStart >= shortestRun)
			counts[*runStart] += (uint32_t)(runEnd - runStart);
		runStart = runEnd;
	}

	std::vector<FlatColor> result;
	for (const auto& [color, count] : counts)
	{
		if (count >= picture.size() / 1000)
			result.push_back({ color, count });
	}
	// By colour too, so that equal counts give the same order every time
	std::ranges::sort(result, [](const FlatColor& a, const FlatColor& b) { return std::pair{ a.count, a.color } > std::pair{ b.count, b.color }; });
	if (result.size() > maxFlatColors)
		result.resize(maxFlatColors);
	return result;
}

// The picture's pixels of nearly the same colour
struct ColorGroup
{
	Vec3 mean; // sRGB
	Vec3 position; // Perceptual
	double count;
};

// Leaves out the pixels counted in flatColors
[[nodiscard]] std::vector<ColorGroup> groupedColors(const std::span<const QRgb> picture, const std::span<const FlatColor> flatColors)
{
	constexpr int bits = 5;
	struct Sum { uint64_t red = 0, green = 0, blue = 0, count = 0; };
	std::vector<Sum> sums(size_t{ 1 } << (3 * bits));
	const auto sumOf = [&sums](const QRgb color) -> Sum& {
		constexpr int dropped = 8 - bits;
		return sums[(size_t)((qRed(color) >> dropped << (2 * bits)) | (qGreen(color) >> dropped << bits) | (qBlue(color) >> dropped))];
	};
	for (const QRgb pixel : picture)
	{
		Sum& sum = sumOf(pixel);
		sum.red += (uint64_t)qRed(pixel);
		sum.green += (uint64_t)qGreen(pixel);
		sum.blue += (uint64_t)qBlue(pixel);
		++sum.count;
	}
	for (const FlatColor& flat : flatColors)
	{
		Sum& sum = sumOf(flat.color);
		sum.red -= flat.count * (uint64_t)qRed(flat.color);
		sum.green -= flat.count * (uint64_t)qGreen(flat.color);
		sum.blue -= flat.count * (uint64_t)qBlue(flat.color);
		sum.count -= flat.count;
	}

	std::vector<ColorGroup> groups;
	for (const Sum& sum : sums)
	{
		if (sum.count == 0)
			continue;
		const double count = (double)sum.count;
		const Vec3 mean{ (float)((double)sum.red / count), (float)((double)sum.green / count), (float)((double)sum.blue / count) };
		groups.push_back({ mean, perceptual(mean), count });
	}
	return groups;
}

// Groups that will share one palette colour
struct Box
{
	std::span<ColorGroup> groups;
	size_t widestAxis = 0;
	float error = 0.0f; // The summed squared distance of the pixels from their mean along the widest axis. 0 for a single group.
};

[[nodiscard]] Box boxOf(const std::span<ColorGroup> groups)
{
	double count = 0.0;
	std::array<double, 3> sum{}, squares{};
	for (const ColorGroup& group : groups)
	{
		count += group.count;
		for (size_t axis = 0; axis < 3; ++axis)
		{
			sum[axis] += (double)group.position[axis] * group.count;
			squares[axis] += (double)group.position[axis] * (double)group.position[axis] * group.count;
		}
	}
	Box box{ .groups = groups };
	if (groups.size() < 2) // Rounding could leave an error
		return box;
	for (size_t axis = 0; axis < 3; ++axis)
	{
		if (const float error = (float)(squares[axis] - sum[axis] * sum[axis] / count); error > box.error)
		{
			box.error = error;
			box.widestAxis = axis;
		}
	}
	return box;
}

// Divides the box across its widest axis where the two parts' errors add up to the least. Requires at least two groups.
[[nodiscard]] std::pair<Box, Box> divided(const Box& box)
{
	const size_t axis = box.widestAxis;
	std::ranges::sort(box.groups, {}, [axis](const ColorGroup& group) { return group.position[axis]; });
	double totalSum = 0.0, totalCount = 0.0;
	for (const ColorGroup& group : box.groups)
	{
		totalSum += (double)group.position[axis] * group.count;
		totalCount += group.count;
	}

	size_t firstPart = 1;
	double sum = 0.0, count = 0.0, highestScore = -1.0;
	for (size_t i = 0; i + 1 < box.groups.size(); ++i)
	{
		sum += (double)box.groups[i].position[axis] * box.groups[i].count;
		count += box.groups[i].count;
		// The error is the same constant minus this for every place
		const double score = sum * sum / count + (totalSum - sum) * (totalSum - sum) / (totalCount - count);
		if (score > highestScore)
		{
			highestScore = score;
			firstPart = i + 1;
		}
	}
	return { boxOf(box.groups.first(firstPart)), boxOf(box.groups.subspan(firstPart)) };
}

[[nodiscard]] size_t nearestIndex(const std::span<const Vec3> positions, const Vec3& position) noexcept
{
	size_t nearest = 0;
	float leastDistance = std::numeric_limits<float>::max();
	for (size_t i = 0; i < positions.size(); ++i)
	{
		if (const float distance = squaredDistance(positions[i], position); distance < leastDistance)
		{
			leastDistance = distance;
			nearest = i;
		}
	}
	return nearest;
}

// A channel as Sixel states it: in whole percent
[[nodiscard]] int percentOf(const float channel) noexcept
{
	return (int)std::lround(channel * 100.0f / 255.0f);
}

struct Palette
{
	std::vector<std::array<int, 3>> percent;
	std::vector<Vec3> srgb; // Before the rounding to percent
	std::vector<Vec3> positions; // Perceptual
};

// Starts with the flat colours, unchanged and in their order
[[nodiscard]] Palette choosePalette(const std::span<const QRgb> picture, const std::span<const FlatColor> flatColors)
{
	std::vector<ColorGroup> groups = groupedColors(picture, flatColors);
	std::vector<Box> boxes;
	if (!groups.empty())
		boxes.push_back(boxOf(groups));
	while (!boxes.empty() && flatColors.size() + boxes.size() < maxColors)
	{
		const auto worst = std::ranges::max_element(boxes, {}, &Box::error);
		if (worst->error <= 0.0f)
			break;
		auto [first, second] = divided(*worst);
		*worst = first;
		boxes.push_back(second);
	}

	std::vector<Vec3> means;
	means.reserve(flatColors.size() + boxes.size());
	for (const FlatColor& flat : flatColors)
		means.push_back({ (float)qRed(flat.color), (float)qGreen(flat.color), (float)qBlue(flat.color) });
	const auto meanOf = [](const std::array<double, 4>& sum) { return Vec3{ (float)(sum[0] / sum[3]), (float)(sum[1] / sum[3]), (float)(sum[2] / sum[3]) }; };
	const auto addTo = [](std::array<double, 4>& sum, const ColorGroup& group) {
		for (size_t i = 0; i < 3; ++i)
			sum[i] += (double)group.mean[i] * group.count;
		sum[3] += group.count;
	};
	for (const Box& box : boxes)
	{
		std::array<double, 4> sum{};
		for (const ColorGroup& group : box.groups)
			addTo(sum, group);
		means.push_back(meanOf(sum));
	}

	// The boxes' sides are not where the nearest colour changes: moves each colour to the mean of the groups nearest to it
	constexpr int refinements = 3;
	for (int pass = 0; pass < refinements; ++pass)
	{
		std::vector<Vec3> positions(means.size());
		std::ranges::transform(means, positions.begin(), perceptual);
		std::vector<std::array<double, 4>> sums(means.size());
		for (const ColorGroup& group : groups)
			addTo(sums[nearestIndex(positions, group.position)], group);
		for (size_t i = flatColors.size(); i < means.size(); ++i)
		{
			if (sums[i][3] > 0.0)
				means[i] = meanOf(sums[i]);
		}
	}

	Palette palette;
	for (const Vec3& mean : means)
	{
		palette.percent.push_back({ percentOf(mean[0]), percentOf(mean[1]), percentOf(mean[2]) });
		palette.srgb.push_back(mean);
		palette.positions.push_back(perceptual(mean));
	}
	return palette;
}

// The palette index of each pixel, row by row. Spreads each pixel's error over its neighbours (Floyd-Steinberg, in alternating directions).
// Leaves out the rounding to percent: too small to see, it would add up over a flat area into dots of another colour.
// The flat colours are the palette's first: their pixels get exactly them.
[[nodiscard]] std::vector<uint8_t> ditheredIndices(const std::span<const QRgb> picture, const int width, const Palette& palette, const std::span<const FlatColor> flatColors, const std::atomic<bool>& cancelled)
{
	std::vector<uint8_t> indices(picture.size());

	// The nearest palette colours found so far, by the colour's top bits
	constexpr int bits = 6;
	constexpr int16_t unknown = -1;
	std::vector<int16_t> nearest(size_t{ 1 } << (3 * bits), unknown);
	const auto nearestTo = [&](const Vec3& color) {
		const std::array<int, 3> cell{ (int)color[0] >> (8 - bits), (int)color[1] >> (8 - bits), (int)color[2] >> (8 - bits) };
		int16_t& index = nearest[(size_t)((cell[0] << (2 * bits)) | (cell[1] << bits) | cell[2])];
		if (index == unknown)
		{
			constexpr float cellSize = (float)(1 << (8 - bits));
			const Vec3 center{ ((float)cell[0] + 0.5f) * cellSize, ((float)cell[1] + 0.5f) * cellSize, ((float)cell[2] + 0.5f) * cellSize };
			index = (int16_t)nearestIndex(palette.positions, perceptual(center));
		}
		return (uint8_t)index;
	};

	// Below 1, so that a small error every pixel of a flat area repeats fades instead of adding up into dots
	constexpr float spreadShare = 0.875f;
	// One more element at each end takes the error that leaves the picture
	std::vector<Vec3> errors((size_t)width + 2), errorsBelow((size_t)width + 2);
	QRgb lastPixel = picture.front();
	flat_map<QRgb, uint8_t> flatIndexByColor;
	for (size_t i = 0; i < flatColors.size(); ++i)
		flatIndexByColor.try_emplace(flatColors[i].color, (uint8_t)i);
	const uint8_t* flatIndex = flatIndexByColor.find_value(lastPixel); // Of lastPixel; null for none
	int step = 1;
	for (size_t lineStart = 0; lineStart < picture.size() && !cancelled; lineStart += (size_t)width, step = -step)
	{
		for (int i = 0, x = step > 0 ? 0 : width - 1; i < width; ++i, x += step)
		{
			const size_t slot = (size_t)x + 1;
			const QRgb pixel = picture[lineStart + (size_t)x];
			if (pixel != lastPixel)
			{
				lastPixel = pixel;
				flatIndex = flatIndexByColor.find_value(pixel);
			}
			if (flatIndex)
			{
				indices[lineStart + (size_t)x] = *flatIndex;
				continue;
			}

			Vec3 wanted{ (float)qRed(pixel), (float)qGreen(pixel), (float)qBlue(pixel) };
			for (size_t channel = 0; channel < 3; ++channel)
				wanted[channel] = std::clamp(wanted[channel] + errors[slot][channel], 0.0f, 255.0f);

			const uint8_t index = nearestTo(wanted);
			indices[lineStart + (size_t)x] = index;
			for (size_t channel = 0; channel < 3; ++channel)
			{
				const float error = (wanted[channel] - palette.srgb[index][channel]) * (spreadShare / 16.0f);
				errors[slot + (size_t)step][channel] += error * 7.0f;
				errorsBelow[slot - (size_t)step][channel] += error * 3.0f;
				errorsBelow[slot][channel] += error * 5.0f;
				errorsBelow[slot + (size_t)step][channel] += error;
			}
		}
		std::swap(errors, errorsBelow);
		std::ranges::fill(errorsBelow, Vec3{});
	}
	return indices;
}

void appendRun(QByteArray& output, const uint8_t sixel, const int length)
{
	const char c = (char)('?' + sixel);
	if (length > 3)
		output.append('!').append(QByteArray::number(length)).append(c);
	else
		output.append(length, c);
}

} // namespace

QByteArray sixelImage(const QImage& image, const QSize size, const QRgb background, const std::atomic<bool>& cancelled)
{
	const std::vector<QRgb> picture = pictureOf(image, size, background);
	if (picture.empty() || cancelled)
		return {};

	const int width = size.width(), height = size.height();
	const std::vector<FlatColor> flats = flatColors(picture);
	const Palette palette = choosePalette(picture, flats);
	const std::vector<uint8_t> indices = ditheredIndices(picture, width, palette, flats, cancelled);

	QByteArray output;
	output.reserve((qsizetype)width * height * 3 / 2);
	// 0;1: pixels that no colour sets stay as they are; 1;1: square pixels
	output.append("\x1BP0;1;0q\"1;1;").append(QByteArray::number(width)).append(';').append(QByteArray::number(height));
	for (size_t i = 0; i < palette.percent.size(); ++i)
	{
		output.append('#').append(QByteArray::number((int)i)).append(";2");
		for (const int percent : palette.percent[i])
			output.append(';').append(QByteArray::number(percent));
	}

	// A band is six rows of pixels. It is drawn once for each of its colours, a character holding one colour's pixels of a column as bits.
	constexpr int bandHeight = 6;
	struct ColorRow
	{
		std::vector<uint8_t> sixels;
		int first = 0, last = -1; // The columns with pixels
	};
	std::vector<ColorRow> rows(palette.percent.size());
	for (ColorRow& row : rows)
		row.sixels.resize((size_t)width, 0);
	for (int top = 0; top < height; top += bandHeight)
	{
		if (cancelled)
			return {};
		for (int y = top; y < std::min(top + bandHeight, height); ++y)
		{
			const uint8_t* const line = &indices[(size_t)y * (size_t)width];
			for (int x = 0; x < width; ++x)
			{
				ColorRow& row = rows[line[x]];
				if (row.last < 0)
					row.first = row.last = x;
				row.first = std::min(row.first, x);
				row.last = std::max(row.last, x);
				row.sixels[(size_t)x] |= (uint8_t)(1 << (y - top));
			}
		}

		for (size_t color = 0; color < rows.size(); ++color)
		{
			ColorRow& row = rows[color];
			if (row.last < 0)
				continue;
			output.append('#').append(QByteArray::number((int)color));
			if (row.first > 0)
				appendRun(output, 0, row.first);
			for (int x = row.first; x <= row.last;)
			{
				const uint8_t sixel = row.sixels[(size_t)x];
				int end = x + 1;
				while (end <= row.last && row.sixels[(size_t)end] == sixel)
					++end;
				appendRun(output, sixel, end - x);
				x = end;
			}
			output.append('$'); // Back to the band's start
			std::fill(row.sixels.begin() + row.first, row.sixels.begin() + row.last + 1, uint8_t{ 0 });
			row.first = 0;
			row.last = -1;
		}
		output.append('-'); // To the next band
	}
	output.append("\x1B\\");
	return output;
}
