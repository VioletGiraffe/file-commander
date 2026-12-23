#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QRgb>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <vector>

class QImage;

enum class ImageGlyphs
{
	Halves, // ▀ and ▌
	AllBlocks // Also the eighth blocks and the quadrants
};

// Halves in the classic Windows console: the fonts it usually has lack the other blocks
[[nodiscard]] ImageGlyphs imageGlyphsForTerminal();

// The space an image takes when shrunk to fit, never enlarged: at full size a pixel takes one column and half a row
struct ImageFit
{
	int columns = 0, halfRows = 0; // 0 when there is no image or no space
	bool shrunk = false;

	[[nodiscard]] int rows() const noexcept { return (halfRows + 1) / 2; }
};
[[nodiscard]] ImageFit fitImage(QSize imageSize, int maxColumns, int maxRows) noexcept;

struct ImageCell
{
	const char* glyph; // UTF-8, one column wide
	QRgb foreground, background;
};

struct ImageCells
{
	int columns = 0, rows = 0;
	std::vector<ImageCell> cells; // Row by row
};

// The image in the space fitImage gives it.
// A shrunk image is sharpened, except in its texture.
// Transparent pixels show the background. Empty when there is no image or no space, or the image cannot be converted.
[[nodiscard]] ImageCells imageCells(const QImage& image, int maxColumns, int maxRows, QRgb background, ImageGlyphs glyphs);
