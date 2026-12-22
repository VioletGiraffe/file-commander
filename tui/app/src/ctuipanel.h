#pragma once

#include "cpanel.h"


// Submodule includes
#include "ctuidialogs.h"


#include <functional>
#include <optional>
#include <stdint.h>

class CController;
class CTuiColumnHeader;
class CTuiFileList;
class CTuiFilterLine;
class CTuiStatusLine;
class CTuiTabStrip;

// The menus, the status line and the panel's own keys send these; the focused panel carries them out
inline constexpr ushort cmCopyItems = 1001, cmMoveItems = 1002, cmDeleteItems = 1003, cmDeleteItemsPermanently = 1004,
	cmRenameItem = 1005, cmCreateFolder = 1006, cmCreateFile = 1007, cmViewFile = 1008, cmEditFile = 1009,
	cmCopyPaths = 1010, cmGoUp = 1011, cmGoBack = 1012, cmGoForward = 1013, cmGoToFolder = 1014,
	cmRefresh = 1015, cmToggleHiddenFiles = 1016, cmOpenFilterLine = 1017,
	cmSortByName = 1018, cmSortByExtension = 1019, cmSortByDate = 1020, cmSortBySize = 1021,
	cmToggleSelectionAndMoveDown = 1022, cmToggleSelectionCalculateSizeAndMoveDown = 1023, cmInvertSelection = 1024,
	cmSelectByPattern = 1025, cmDeselectByPattern = 1026, cmSelectByExtension = 1027, cmOpenShell = 1028,
	cmNewTab = 1029, cmCloseTab = 1030, cmReopenClosedTab = 1031, cmDuplicateTab = 1032, cmCloseOtherTabs = 1033,
	cmNextTab = 1034, cmPreviousTab = 1035, cmOpenFolderInNewTab = 1036, cmGoToFileLocation = 1037, cmBatchRename = 1038,
	cmCalculateOccupiedSpace = 1039;
// cmActivateTab1 + n activates the tab at position n, for n up to 8
inline constexpr ushort cmActivateTab1 = 1040, tabPositionCommandCount = 9;
inline constexpr ushort cmShowFolderHistory = 1049, cmShowFavorites = 1050, cmShowAllFilesBelow = 1051, cmJumpToFirstFile = 1052, cmCalculateEachFolderSize = 1053,
	cmCompareFiles = 1054, cmCopyItemsAskingFirst = 1055, cmMoveItemsAskingFirst = 1056;

// The side's half of the desktop: the left panel gets the narrower half of an odd width
[[nodiscard]] TRect panelBounds(TPoint desktopSize, Panel side);

// One side: a window showing the active tab's folder
class CTuiPanel final : public CTuiPathTitledWindow, public PanelContentsChangedListener
{
public:
	CTuiPanel(TPoint desktopSize, CController& controller, Panel side);

	// Called when the row under the cursor may have changed: the cursor moved, or the rows did
	std::function<void()> onCurrentItemChanged;
	// Empty unless the cursor is on a file
	[[nodiscard]] QString currentFilePath() const;

	// Takes the side's half of the desktop: Turbo Vision's relative growth drifts toward one panel over many one-column resizes
	void calcBounds(TRect& bounds, TPoint delta) override;
	void changeBounds(const TRect& bounds) override;
	void handleEvent(TEvent& event) override;
	void setState(ushort aState, Boolean enable) override;
	TPalette& getPalette() const override;

	void onPanelContentsChanged(Panel p, qulonglong tabId, FileListRefreshCause operation, const PanelContentsChange& change) override;
	void onPanelContentsInvalidated(Panel p, qulonglong tabId) override;

	// Lists the volumes and shows the chosen one
	void chooseVolume();
	// Opens the folder in a new tab with the sorting of sortingSourceTabId, a tab of either side, and activates it
	void openTab(const QString& path, qulonglong sortingSourceTabId);

private:
	struct ListedView
	{
		qulonglong tabId = 0;
		uint64_t navigationId = 0;

		[[nodiscard]] bool operator==(const ListedView&) const = default;
	};

	// False for a command the panel does not carry out
	bool runCommand(ushort command);

	// change: what onPanelContentsChanged() received; a full one, the default, refills from the panel's committed listing
	void fillFromPanel(FileListRefreshCause cause = refreshCauseOther, const PanelContentsChange& change = {});
	// For a listing that is still running when _showEmptyListTimer expires
	void showEmptyListWhileListing();
	// Copies the core's selection into the list
	void showCoreSelection();
	void updateStatusLine();
	void startProgressPoll();
	// Shows the running sizes of folders in their Size cells.
	// Keeps _progressPollTimer running while a flattened listing or a size calculation is in progress, and stops it once neither is.
	// The status line shows a flattened listing's progress: the caller updates it.
	void showBackgroundProgress();

	void activateCurrentItem();
	void toggleCurrentItemSelection();
	// Asks for the pattern, prefilled with "*"
	void selectItemsByPattern(bool selected);
	void renameCurrentItem();
	// Each asks for the name, prefilled with the current item's
	void createFolder();
	void createFile();
	void goToTypedPath();
	// Lists the recent folders, with the cursor on the one before the current folder
	void chooseRecentFolder();
	// Edits the favorites, and goes to the one chosen
	void showFavorites();
	// Shows the statistics of the selected items, or else of the current one, and goes to the largest file chosen
	void showOccupiedSpace();
	// The current file against the other side's: see filesToCompare()
	void compareFileWithOtherSide();
	// Empty for none and for [..]
	[[nodiscard]] QString currentItemName() const;
	// The same field again reverses the order
	void sortBy(FileListSortField field);

	void openTabSortedAsActiveOne(const QString& path);
	void activateTab(qulonglong tabId);
	// offset: 1 for the next tab, -1 for the previous, wrapping around
	void activateNeighbourTab(int offset);
	// The active tab's listing, selection, sorting and filter
	void showActiveTab();
	// The strip shows only while the side has more than one tab
	void updateTabStrip();

	void openFilterLine();
	void applyFilter(const QString& filterText);
	void closeFilterLine();
	void setViewShown(TView* view, bool shown);
	// The tab strip, while shown, takes the first rows and the column header the next.
	// The status line takes the last two rows, and the filter line, while shown, the row above them.
	void layOutViews();
	// The rows the tab strip takes: none while hidden
	[[nodiscard]] int tabStripRows() const;

	// The folder, after "Search results: " while the panel shows them
	void updateTitle();
	[[nodiscard]] bool isActiveTab(Panel p, qulonglong tabId) const;

private:
	CController& _controller;
	const Panel _side;
	// Owned by this window
	CTuiTabStrip* _tabStrip;
	CTuiColumnHeader* _columnHeader;
	CTuiFileList* _fileList;
	CTuiFilterLine* _filterLine;
	CTuiStatusLine* _statusLine;
	TTimerId _showEmptyListTimer = nullptr; // Non-null while the screen shows rows the list no longer holds
	TTimerId _progressPollTimer = nullptr; // Non-null while a flattened listing or a folder size calculation is in progress
	std::optional<ListedView> _listedView; // The view whose committed listing _fileList holds
};
