#include "ctuipalette.h"
#include "ctuicolourtheme.h"

// Submodule includes
#include "ctuistockpalette.h"


#define Uses_TWindow
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <iterator>
#include <span>
#include <vector>

namespace {

constexpr size_t panelEntryCount = ppLastEntry - ppFileListRow + 1, hintLineEntryCount = 6, keyBarEntryCount = 7;
// The panel's entries follow Turbo Vision's, then come the hint row's and the key bar's
constexpr uchar firstPanelApplicationEntry = stockApplicationEntryCount + 1;
constexpr uchar firstHintLineApplicationEntry = firstPanelApplicationEntry + panelEntryCount;
constexpr uchar firstKeyBarApplicationEntry = firstHintLineApplicationEntry + hintLineEntryCount;
constexpr size_t applicationEntryCount = firstKeyBarApplicationEntry - 1 + keyBarEntryCount;

[[nodiscard]] TPalette applicationPaletteFor(const ThemeParameters& c)
{
	const StockColours& s = c.stock;

	// Entry 1: the desktop
	const TColorAttr desktopColors[]{
		{ c.panelBack, s.menuBack },
	};

	// Entries 8-15: blue windows, the panels' type
	const TColorAttr blueWindowColors[]{
		{ c.framePassive, c.panelBack }, // Frame passive
		{ c.frameActive, c.panelBack },  // Frame active
		{ s.frameIcons, c.panelBack },   // Frame icons
		{ c.panelBack, c.tabBack },      // Scroll bar page area
		{ c.panelBack, c.tabBack },      // Scroll bar controls
		{ c.selectedText, c.panelBack }, // Scroller normal text
		{ c.panelBack, c.framePassive }, // Scroller selected text
		{ c.frameActive, c.panelBack },  // Reserved
	};

	// The panel's entries, in PanelPaletteEntry order
	const TColorAttr panelColors[]{
		{ c.fileText, c.panelBack },             // ppFileListRow
		{ c.fileDetailText, c.panelBack },       // ppFileListRowDetails
		{ c.selectedText, c.panelBack },         // ppFileListSelectedRow
		{ c.fileText, c.rowBandBack },           // ppFileListBandRow
		{ c.fileDetailText, c.rowBandBack },     // ppFileListBandRowDetails
		{ c.selectedText, c.rowBandBack },       // ppFileListBandSelectedRow
		{ c.cursorText, c.cursorBack },          // ppFileListCursor
		{ c.cursorSelectedText, c.cursorBack },  // ppFileListSelectedCursor
		{ c.columnHeader, c.columnHeaderBack },  // ppColumnHeader
		{ c.statusText, c.panelBack },           // ppStatusText
		{ c.tabText, c.tabBack },                // ppActiveTab
		{ c.tabText, c.tabBack },                // ppFilterText
		{ c.frameActive, c.panelBack },          // ppFilterSelectedText
		{ s.frameIcons, c.tabBack },             // ppFilterArrows
		{ c.separator, c.panelBack },            // ppColumnSeparator
		{ c.separator, c.rowBandBack },          // ppBandColumnSeparator
		{ c.cursorSeparator, c.cursorBack },     // ppCursorColumnSeparator
		{ c.separator, c.columnHeaderBack },     // ppHeaderColumnSeparator
		{ c.statusValue, c.panelBack },          // ppStatusValue
		{ c.statusDivider, c.panelBack },        // ppStatusDivider
		{ c.columnHeader, c.panelBack },         // ppHexOffset
	};

	// The hint row's entries
	const TColorAttr hintLineColors[]{
		{ c.hintText, c.bottomBack },                    // Normal text
		{ s.disabledText, c.bottomBack },                // Disabled text
		{ c.hintKey, c.bottomBack },                     // Shortcut
		{ s.menuSelectedText, s.menuSelectedBack },      // Selected
		{ s.disabledText, s.menuSelectedBack },          // Selected disabled
		{ s.menuSelectedShortcut, s.menuSelectedBack },  // Selected shortcut
	};

	// The key bar's entries
	const TColorAttr keyBarColors[]{
		{ c.keyLabelText, c.keyLabelBack },          // Label
		{ s.disabledText, c.keyLabelBack },          // Disabled item
		{ c.keyText, c.keyBack },                    // Key
		{ s.menuSelectedText, s.menuSelectedBack },  // Pressed label
		{ s.disabledText, s.menuSelectedBack },      // Pressed disabled item
		{ s.selectionText, s.menuSelectedBack },     // Pressed key
		{ c.keyBarBack, c.keyBarBack },              // Background
	};
	static_assert(std::size(blueWindowColors) == 8);
	static_assert(std::size(panelColors) == panelEntryCount && std::size(hintLineColors) == hintLineEntryCount && std::size(keyBarColors) == keyBarEntryCount);

	std::vector<TColorAttr> entries = stockApplicationEntries(s);
	entries.resize(applicationEntryCount);
	const auto place = [&entries](size_t firstEntry, std::span<const TColorAttr> colors) {
		for (size_t i = 0; i < colors.size(); ++i)
			entries[firstEntry - 1 + i] = colors[i];
	};
	place(1, desktopColors);
	place(8, blueWindowColors);
	place(firstPanelApplicationEntry, panelColors);
	place(firstHintLineApplicationEntry, hintLineColors);
	place(firstKeyBarApplicationEntry, keyBarColors);
	return TPalette{ entries.data(), (ushort)entries.size() };
}

const ColourTheme* appliedTheme = &defaultColourTheme();

} // namespace

void applyColourTheme(const ColourTheme& theme)
{
	applicationPalette() = applicationPaletteFor(theme.parameters);
	appliedTheme = &theme;
}

const ColourTheme& appliedColourTheme()
{
	return *appliedTheme;
}

TPalette& applicationPalette()
{
	static TPalette palette = applicationPaletteFor(defaultColourTheme().parameters);
	return palette;
}

TPalette& hintLinePalette()
{
	static TPalette palette = applicationEntriesPalette(firstHintLineApplicationEntry, hintLineEntryCount);
	return palette;
}

TPalette& keyBarPalette()
{
	static TPalette palette = applicationEntriesPalette(firstKeyBarApplicationEntry, keyBarEntryCount);
	return palette;
}

TPalette& panelPalette()
{
	static TPalette palette = [] {
		static constexpr char blueWindowEntries[] = cpBlueWindow;
		static_assert(sizeof(blueWindowEntries) == ppFileListRow);
		std::array<TColorAttr, ppLastEntry> entries{};
		for (int entry = 1; entry <= ppLastEntry; ++entry)
			entries[(size_t)entry - 1] = TColorAttr{ entry < ppFileListRow ? (uchar)blueWindowEntries[entry - 1] : firstPanelApplicationEntry + entry - ppFileListRow };
		return TPalette{ entries.data(), (ushort)entries.size() };
	}();
	return palette;
}
