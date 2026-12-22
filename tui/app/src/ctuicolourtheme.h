#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "ctuistockpalette.h"


#define Uses_TColorAttr
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
RESTORE_COMPILER_WARNINGS

#include <span>

// A theme's colours by role, and the few shapes it chooses: the row bands, the column header's case, the status line's divider.
// The application palette pairs the colours into its entries.
struct ThemeParameters
{
	// The menus and the dialogs. The panels, the hint row and the key bar use some of its colours too.
	StockColours stock;

	TColorRGB panelBack;
	// The file list's rows lie in bands of rowsPerBand rows, every second band on rowBandBack. A theme without bands sets neither.
	TColorRGB rowBandBack = panelBack;
	int rowsPerBand = 1;
	TColorRGB framePassive, frameActive;
	TColorRGB fileText;
	TColorRGB fileDetailText; // Every column but Name, in rows neither selected nor under the cursor
	TColorRGB selectedText, cursorBack, cursorText, cursorSelectedText, columnHeader, statusText, separator, cursorSeparator;
	TColorRGB columnHeaderBack = panelBack;
	bool uppercaseColumnHeader = false;
	TColorRGB statusValue = statusText; // The status line's numbers, sizes and dates
	// A line across the status line's first row, which is blank otherwise. A theme without the line sets neither.
	bool statusDividerLine = false;
	TColorRGB statusDivider = separator;
	TColorRGB tabBack, tabText; // The active tab and the filter line

	TColorRGB bottomBack, hintText, hintKey, keyBack, keyText, keyLabelBack, keyLabelText;
	TColorRGB keyBarBack; // Between the key bar's items
};

struct ColourTheme
{
	enum class Polarity : uchar { Dark, Light };

	const char* id; // The settings store it: never changes
	const char* name;
	Polarity polarity;
	ThemeParameters parameters;
};

[[nodiscard]] std::span<const ColourTheme> colourThemes();
[[nodiscard]] const ColourTheme& defaultColourTheme();
