#include "stylesheet.h"
#include "theme.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "theme/colorutils.h"
#include "theme/cstylesheettokens.h"
#include "theme/cthemeiconhandler.h"


DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <iterator>
#include <utility>

// A widget is drawn either by the base style or from its rules, never by both: a rule that sets a border or a
// background takes the whole widget, sub-controls included. Each section therefore styles its control completely.
// Controls with no section here are drawn by the base style from the palette.

namespace {

// outline: none - the focused button is marked by its border; without it the base style adds its own focus frame
constexpr char kPushButtons[] = R"(
	QPushButton {
		background: @surface@;
		border: 1px solid @border@;
		border-radius: @controlRadius@px;
		padding: 5px 9px;
		outline: none;
	}
	QPushButton:hover { border-color: @borderStrong@; }
	QPushButton:default, QPushButton:focus { border-color: @accent@; }
	QPushButton:pressed, QPushButton:checked { background: @accentBg@; border-color: @accent@; }
	QPushButton:disabled { color: @textDisabled@; border-color: @borderSubtle@; }
)";

constexpr char kToolButtons[] = R"(
	QToolButton {
		background: transparent;
		border: 1px solid transparent;
		border-radius: @controlRadius@px;
		padding: 2px;
	}
	QToolButton:hover { background: @surface@; border-color: @border@; }
	QToolButton:pressed, QToolButton:checked { background: @accentBg@; border-color: @accent@; }
)";

// The line edit inside a combo box, a spin box or an item view is framed by its host.
constexpr char kLineEdits[] = R"(
	QLineEdit {
		background: palette(base);
		border: 1px solid @border@;
		border-radius: @controlRadius@px;
		padding: 4px 8px;
		selection-background-color: @selectionBg@;
		selection-color: @selectionFg@;
	}
	QLineEdit:focus { border-color: @accent@; }
	QLineEdit:disabled { color: @textDisabled@; }

	QComboBox QLineEdit, QAbstractSpinBox QLineEdit { border: none; border-radius: 0; padding: 0; background: transparent; }
	QAbstractItemView QLineEdit { border: 1px solid @accent@; border-radius: 3px; padding: 0 1px; }
)";

// ::drop-down and ::down-arrow go together: without them the stylesheet engine draws a bevelled arrow button itself.
// ::item padding: a styled popup loses the base style's item margins.
// The popup states its text colour: QComboBox gives the popup its own palette, with the colours of the combo box's rule.
constexpr char kComboBoxes[] = R"(
	QComboBox {
		background: @surface@;
		border: 1px solid @border@;
		border-radius: @controlRadius@px;
		padding: 4px 8px;
	}
	QComboBox:hover { border-color: @borderStrong@; }
	QComboBox:focus, QComboBox:on { border-color: @accent@; }
	QComboBox::drop-down {
		subcontrol-origin: padding;
		subcontrol-position: center right;
		border: none;
		background: transparent;
		width: 18px;
	}
	QComboBox::down-arrow { image: url(@comboArrowIcon@); width: 10px; height: 7px; }
	QComboBox QAbstractItemView {
		background: palette(base);
		color: @text@;
		border: 1px solid @border@;
		outline: none;
		selection-background-color: @selectionBg@;
		selection-color: @selectionFg@;
	}
	QComboBox QAbstractItemView::item { padding: 4px 8px; }
)";

// No radius on the menu itself: a popup window's corners stay square behind a rounded border.
constexpr char kMenus[] = R"(
	QMenu { background: @surface@; border: 1px solid @border@; padding: 4px; }
	QMenu::item { border-radius: @menuItemRadius@px; padding: 5px 24px 5px 12px; }
	QMenu::item:selected { background: @accentBg@; color: @accentText@; }
	QMenu::item:disabled { color: @textDisabled@; }
	QMenu::separator { height: 1px; background: @borderSubtle@; margin: 4px 8px; }

	QMenuBar { background: transparent; }
	QMenuBar::item { background: transparent; border-radius: @menuItemRadius@px; padding: 4px 9px; }
	QMenuBar::item:selected, QMenuBar::item:pressed { background: @accentBg@; color: @accentText@; }
)";

constexpr char kScrollBars[] = R"(
	QScrollBar:vertical { background: transparent; border: none; width: @scrollBarThickness@px; margin: 0; }
	QScrollBar::handle:vertical { background: @borderStrong@; border-radius: @scrollBarHandleRadius@px; min-height: 24px; }
	QScrollBar::handle:vertical:hover { background: @textDim@; }
	QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
	QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }

	QScrollBar:horizontal { background: transparent; border: none; height: @scrollBarThickness@px; margin: 0; }
	QScrollBar::handle:horizontal { background: @borderStrong@; border-radius: @scrollBarHandleRadius@px; min-width: 24px; }
	QScrollBar::handle:horizontal:hover { background: @textDim@; }
	QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
	QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
)";

constexpr char kGroupBoxes[] = R"(
	QGroupBox {
		border: 1px solid @border@;
		border-radius: @controlRadius@px;
		margin-top: 1ex;
		padding-top: 4px;
	}
	QGroupBox::title {
		subcontrol-origin: margin;
		subcontrol-position: top left;
		left: 8px;
		padding: 0 3px;
		background-color: palette(window);
		color: @textDim@;
	}
)";

// The panel's tabs are a CTabStrip: push buttons with a close button inside, and a frame that marks a drag's drop position.
// A strip tab's rules also undo what the QPushButton rules set for hover and checked.
// A strip tab's hover rule comes before its checked rule: a checked tab keeps its border colour on hover.
constexpr char kTabs[] = R"(
	QTabBar::tab, CTabStrip > QPushButton {
		background: transparent;
		border: none;
		border-bottom: 2px solid transparent;
		border-radius: 0;
		padding: 6px 12px;
		color: @textDim@;
	}
	QTabBar::tab:hover:!selected { color: @text@; }
	CTabStrip > QPushButton:hover { border-color: transparent; color: @text@; }
	QTabBar::tab:selected, CTabStrip > QPushButton:checked { background: transparent; color: @text@; border-bottom-color: @accent@; }
	QTabBar::close-button { image: url(@tabCloseIcon@); }
	QTabBar::close-button:hover { image: url(@tabCloseHoverIcon@); }
	CTabStrip > QPushButton > QPushButton { background: transparent; border: none; padding: 0; icon: url(@tabCloseIcon@); }
	CTabStrip > QPushButton > QPushButton:hover { icon: url(@tabCloseHoverIcon@); }
	CTabStrip > QFrame { background: @accent@; border: none; }
	QTabWidget::pane { border: 1px solid @border@; border-radius: @controlRadius@px; }
)";

constexpr char kHeaders[] = R"(
	QHeaderView { background: transparent; }
	QHeaderView::section {
		background: palette(base);
		color: @textDim@;
		border: none;
		border-bottom: 1px solid @border@;
		padding: 5px 8px;
	}
)";

// For FileListLook::uppercaseHeader
// No font in a QHeaderView::section rule, here or in a theme: see CHeaderSortMarkStyle.
constexpr char kUppercaseFileListHeader[] = R"(
	CFileDetailsView QHeaderView { text-transform: uppercase; letter-spacing: 0.08em; }
)";

constexpr char kToolTips[] = R"(
	QToolTip { background-color: @surface@; color: @text@; border: 1px solid @border@; padding: 4px 8px; }
)";

// The text is drawn in one colour across the chunk and the trough, so the chunk is a tint that keeps it readable
constexpr char kProgressBars[] = R"(
	QProgressBar {
		background: @surface@;
		border: 1px solid @border@;
		border-radius: @controlRadius@px;
		text-align: center;
	}
	QProgressBar::chunk { background: @progressChunk@; border-radius: @progressChunkRadius@px; }
)";

// A background on the handle keeps the base style from drawing its grip dots
constexpr char kSplitters[] = R"(
	QSplitter::handle { background: palette(window); }
)";

// A file panel is a card on the window background. CPanelWidget sets the activePanel property.
// The file list's header is transparent: the active panel's background shows through it.
// A drive button's min-width keeps a one-letter label easy to hit. QSS measures an em as the font's line height.
constexpr char kPanels[] = R"(
	CPanelWidget { background: @surface@; border: @panelBorderWidth@px solid @border@; border-radius: @panelRadius@px; }
	CPanelWidget[activePanel="true"] { border-color: @panelActiveBorder@; background: @activePanelBackground@; }

	CFileDetailsView QHeaderView::section { background: transparent; }
	#_driveInfoLabel, #_infoLabel { color: @textDim@; }
	#_infoLabel { padding: 0 @panelPadding@px @panelPadding@px @panelPadding@px; }
	CBreadcrumbBar > QComboBox { background: @windowBg@; }
	CPanelWidget > QToolButton { border-color: @border@; }
	CPanelWidget > QToolButton:hover { background: @surfaceAlt@; border-color: @borderStrong@; }
	CPanelWidget > QToolButton:pressed { background: @accentBg@; border-color: @accent@; }

	#_driveButtonsWidget > QPushButton {
		background: transparent;
		border: 1px solid transparent;
		border-radius: @controlRadius@px;
		padding: 3px 8px;
		min-width: 1.25em;
		color: @textDim@;
	}
	#_driveButtonsWidget > QPushButton:hover { background: @surfaceAlt@; color: @text@; }
	#_driveButtonsWidget > QPushButton:pressed, #_driveButtonsWidget > QPushButton:checked { background: @accentBg@; color: @accentText@; }
)";

// The command line row and the function key bar
constexpr char kMainWindow[] = R"(
	#CMainWindow > #centralwidget > QLabel { color: @textDim@; }
	CFunctionKeyButton { padding: 7px 9px; }
)";

// The flat structure: what differs from the sections above. These come later in the sheet, so they win at equal specificity.
// A QTabBar's gap between tabs is a left margin: a tab's close button sits against the tab's right edge, margin included.
// A CTabStrip's gap is the theme's tabSpacing.
constexpr char kFlatControls[] = R"(
	QMenuBar { background: @accent@; color: @accentFg@; }
	QMenuBar::item { color: @accentFg@; padding: 2px 8px; }
	QMenuBar::item:selected, QMenuBar::item:pressed { background: @accentFg@; color: @accent@; }

	QTabBar::tab, CTabStrip > QPushButton { border-bottom: none; padding: 1px 6px; }
	QTabBar::tab:middle, QTabBar::tab:last { margin-left: 8px; }
	QTabBar::tab:selected, CTabStrip > QPushButton:checked { background: @borderSubtle@; }

	QHeaderView::section {
		border-top: 1px solid @borderSubtle@;
		border-right: 1px solid @borderSubtle@;
		border-bottom: 1px solid @borderSubtle@;
		padding: 3px 8px;
	}
	QHeaderView::section:last { border-right: none; }
)";

// CPanelWidget draws a flat panel's frame itself
constexpr char kFlatPanels[] = R"(
	CPanelWidget { border: none; }

	#_infoLabel { border-top: 1px solid @borderStrong@; padding-top: 4px; }

	#_driveButtonsWidget > QPushButton { padding: 0 5px; font-weight: bold; }
	#_driveButtonsWidget > QPushButton:pressed, #_driveButtonsWidget > QPushButton:checked { background: @text@; color: @windowBg@; }
)";

// PanelLayout::PathInFrame: the frame's top edge runs through the path row, whose widgets are opaque to interrupt the line
constexpr char kPathInFramePanels[] = R"(
	CPanelWidget > QToolButton { background: @windowBg@; border: none; }
)";

// PanelLayout::TabsOnFrame: CPanelWidget fills the inside of its frame, and the window's background shows beside the tabs.
// A tab's padding keeps its text clear of the frame's lines along its edges.
// The summary is below the drives, under the line CPanelWidget draws above them.
constexpr char kTabsOnFramePanels[] = R"(
	CPanelWidget, CPanelWidget[activePanel="true"] { background: transparent; }

	CTabStrip > QPushButton { padding: 5px 10px 3px; }
	CTabStrip > QPushButton:checked { background: transparent; }
	CPanelWidget[activePanel="true"] CTabStrip > QPushButton:checked { color: @accent@; }

	CPanelWidget > QToolButton { background: transparent; border: none; }
	CBreadcrumbBar > QComboBox { background: @surface@; }

	#_infoLabel { border-top: none; padding-top: 0; }
)";

// PathBarStyle::Strip: the path is highlighted in the active panel; CBreadcrumbBar paints its strip, the rules below its editor.
// The path editor and its line edit both state the text colour, in both states: polishing either one sets the line edit's palette,
// and a rule without a colour keeps the one the line edit had.
constexpr char kStripPathBar[] = R"(
	CBreadcrumbBar > QComboBox { border: none; padding: 1px 8px; }
	CBreadcrumbBar > QComboBox, CBreadcrumbBar > QComboBox QLineEdit { color: @text@; font-weight: bold; }
	CPanelWidget[activePanel="true"] > CBreadcrumbBar > QComboBox { background: @accent@; }
	CPanelWidget[activePanel="true"] > CBreadcrumbBar > QComboBox,
	CPanelWidget[activePanel="true"] > CBreadcrumbBar > QComboBox QLineEdit { color: @accentFg@; }
	CPanelWidget[activePanel="true"] > CBreadcrumbBar > QComboBox::down-arrow { image: url(@comboArrowOnAccentIcon@); }
)";

// CFunctionKeyButton draws its label's cell itself
constexpr char kFlatMainWindow[] = R"(
	#CMainWindow > #centralwidget > QComboBox { background: transparent; border: none; }

	CFunctionKeyButton { background: transparent; border: none; padding: 0; }
	CFunctionKeyButton:hover, CFunctionKeyButton:pressed { background: @surfaceAlt@; }
)";

// The kinds without an entry have no glyph
constexpr std::pair<VolumeInfo::Kind, const char*> kDriveGlyphs[] = {
	{ VolumeInfo::Kind::External, "drive_external" },
	{ VolumeInfo::Kind::Optical, "drive_optical" },
	{ VolumeInfo::Kind::Network, "drive_network" },
	{ VolumeInfo::Kind::DiskImage, "drive_image" },
	{ VolumeInfo::Kind::RamDisk, "drive_ramdisk" },
	{ VolumeInfo::Kind::Home, "drive_home" },
};

// Every rule that colours a drive button gets a rule per glyph, with the same selectors narrowed to that glyph's buttons:
// a QSS icon has no colour of its own.
// The narrowing adds equal specificity to each rule, so the glyph rules rank among themselves as the colour rules do.
// Requires a sheet without comments. A drive button's colour must be set by a selector that contains driveButton.
[[nodiscard]] QString driveGlyphRules(const QString& expandedSheet)
{
	static const QRegularExpression ruleExpression{ QStringLiteral("([^{}]*)\\{([^{}]*)\\}") };
	// Not background-color, border-color and the like
	static const QRegularExpression colorExpression{ QStringLiteral("(?:^|[;\\s])color\\s*:\\s*([^;]+)") };
	const QString driveButton = QStringLiteral("#_driveButtonsWidget > QPushButton");

	QString rules;
	for (const QRegularExpressionMatch& rule : ruleExpression.globalMatch(expandedSheet))
	{
		QStringList driveSelectors = rule.captured(1).split(QLatin1Char(','));
		driveSelectors.removeIf([&](const QString& selector) { return !selector.contains(driveButton); });
		if (driveSelectors.isEmpty())
			continue;

		const QRegularExpressionMatch colorDeclaration = colorExpression.match(rule.captured(2));
		if (!colorDeclaration.hasMatch())
			continue;

		const QColor color = QColor::fromString(colorDeclaration.captured(1).trimmed());
		if (!color.isValid())
		{
			assert_unconditional_r((QStringLiteral("A drive button colour that QColor cannot read: ") + colorDeclaration.captured(1)).toStdString());
			continue;
		}

		for (const auto& entry : kDriveGlyphs)
		{
			const QLatin1String glyph{ entry.second };
			const QString glyphButton = driveButton + QStringLiteral("[%1=\"%2\"]").arg(QLatin1String{ driveGlyphProperty }, glyph);
			QStringList glyphSelectors;
			for (const QString& selector : driveSelectors)
				glyphSelectors.push_back(QString{ selector.trimmed() }.replace(driveButton, glyphButton));

			rules += glyphSelectors.join(QStringLiteral(", ")) + QStringLiteral(" { icon: url(") + themeIconUrl(glyph, color) + QStringLiteral("); }\n");
		}
	}

	return rules;
}

} // namespace

QString driveGlyphName(const VolumeInfo::Kind kind)
{
	const auto entry = std::ranges::find(kDriveGlyphs, kind, &std::pair<VolumeInfo::Kind, const char*>::first);
	return entry != std::end(kDriveGlyphs) ? QString{ QLatin1String{ entry->second } } : QString{};
}

QString buildStyleSheet(const Theme& theme)
{
	QString sheet;
	for (const char* section : { kPushButtons, kToolButtons, kLineEdits, kComboBoxes, kMenus, kScrollBars, kGroupBoxes, kTabs,
	                             kHeaders, kToolTips, kProgressBars, kSplitters, kPanels, kMainWindow })
		sheet += QLatin1String(section);

	const bool flat = theme.structure == ThemeStructure::Flat;
	if (flat)
	{
		for (const char* section : { kFlatControls, kFlatPanels, kFlatMainWindow })
			sheet += QLatin1String(section);
	}
	if (theme.panelLayout == PanelLayout::PathInFrame)
		sheet += QLatin1String(kPathInFramePanels);
	else if (theme.panelLayout == PanelLayout::TabsOnFrame)
		sheet += QLatin1String(kTabsOnFramePanels);
	if (theme.pathBar == PathBarStyle::Strip)
		sheet += QLatin1String(kStripPathBar);
	if (theme.fileList.uppercaseHeader)
		sheet += QLatin1String(kUppercaseFileListHeader);
	if (theme.styleSheet)
		sheet += QLatin1String(theme.styleSheet);

	const CBasePalette& palette = theme.palette;
	const ThemeMetrics& metrics = theme.metrics;

	CStyleSheetTokens tokens;
	tokens.addPalette(palette);
	tokens.add(QStringLiteral("controlRadius"), metrics.controlRadius);
	tokens.add(QStringLiteral("panelRadius"), metrics.panelRadius);
	tokens.add(QStringLiteral("panelBorderWidth"), metrics.panelBorderWidth);
	tokens.add(QStringLiteral("panelPadding"), metrics.panelPadding);
	tokens.add(QStringLiteral("panelActiveBorder"), flat ? palette.accent : ColorUtils::mix(palette.border, palette.accent, 0.55f));
	tokens.add(QStringLiteral("activePanelBackground"), theme.fileList.activeBackground.isValid() ? theme.fileList.activeBackground : palette.surface);
	tokens.add(QStringLiteral("cursor"), theme.fileList.cursorColor.isValid() ? theme.fileList.cursorColor : palette.accent);
	tokens.add(QStringLiteral("menuItemRadius"), metrics.menuItemRadius);
	tokens.add(QStringLiteral("scrollBarThickness"), metrics.scrollBarThickness);
	tokens.add(QStringLiteral("scrollBarHandleRadius"), std::min(metrics.scrollBarThickness / 2, metrics.controlRadius));
	tokens.add(QStringLiteral("progressChunk"), ColorUtils::mix(palette.surface, palette.accent, 0.45f));
	tokens.add(QStringLiteral("progressChunkRadius"), std::max(metrics.controlRadius - 1, 0));
	tokens.add(QStringLiteral("comboArrowIcon"), themeIconUrl(QStringLiteral("combobox_down_arrow"), palette.textDim));
	tokens.add(QStringLiteral("comboArrowOnAccentIcon"), themeIconUrl(QStringLiteral("combobox_down_arrow"), palette.accentFg));
	tokens.add(QStringLiteral("tabCloseIcon"), themeIconUrl(QStringLiteral("tab_close"), palette.textDim));
	tokens.add(QStringLiteral("tabCloseHoverIcon"), themeIconUrl(QStringLiteral("tab_close"), palette.text));

	const QString expandedSheet = tokens.expanded(sheet);
	return expandedSheet + driveGlyphRules(expandedSheet);
}
