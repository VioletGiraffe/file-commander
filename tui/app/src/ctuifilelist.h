#pragma once

#include "cfilesystemobject.h"
#include "filelist/filelistsorter.h"
#include "filelist/filetimetext.h"
#include "filelist/foldercontentssummary.h"
#include "filelist/sortedfilelist.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "ctuirowlist.h"
#include "hash/hash_functors.hpp"


#define Uses_TDrawBuffer
#define Uses_TView
#define Uses_TScrollBar
DISABLE_COMPILER_WARNINGS
#include <tvision/tv.h>
#include <3rdparty/ankerl/unordered_dense.h>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <optional>
#include <stdint.h>
#include <utility>
#include <vector>

// A column's cells in a row; one column per sort field
struct FileListColumn
{
	FileListSortField field;
	int x = 0, width = 0;
};
// The columns that fit in a row of `width` cells, in the order Name, Ext, Size, Date.
// Name and the sorted column are always shown; Size, Ext and Date follow, in that priority, while they fit. Name takes the width left over.
[[nodiscard]] std::vector<FileListColumn> fileListColumns(int width, FileListSortField sortField, FileTimeTextLength dateTextLength);

// What item shows in the column. extensionShown: whether the row has an Ext column; listedFolder: see fileListFolderPrefix().
[[nodiscard]] QString fileListCellText(const CFileSystemObject& item, FileListSortField field, bool extensionShown, const QString& listedFolder,
	FileTimeTextLength dateTextLength);
// Size is right-aligned, the others left-aligned
void drawFileListCell(TDrawBuffer& line, const FileListColumn& column, const QString& text, TColorAttr color);
// In the cell before each column but the first, if the setting shows them
void drawFileListColumnSeparators(TDrawBuffer& line, const std::vector<FileListColumn>& columns, TColorAttr color);
// Replaces the setting's value read at the first draw. The lists show it when they are next drawn.
void setFileListColumnSeparatorsShown(bool shown);

// The titles of a file list's columns, with an arrow for the order on the sorted one
class CTuiColumnHeader final : public TView
{
public:
	struct Look
	{
		FileTimeTextLength dateTextLength; // Must match the rows': it sets the columns' widths
		uchar textColourEntry, separatorColourEntry; // In the owner's palette
	};

	CTuiColumnHeader(const TRect& bounds, const Look& look) noexcept;

	void setSorting(FileListSortField field, Qt::SortOrder order);
	// No title shows an arrow, and the columns are those of a list sorted by name
	void clearSorting();
	// Called with the column whose title was clicked
	std::function<void(FileListSortField field)> onColumnClicked;

	void draw() override;
	void handleEvent(TEvent& event) override;

private:
	const Look _look;
	FileListSortField _sortField = FileListSortField::Name;
	std::optional<Qt::SortOrder> _sortOrder = Qt::AscendingOrder; // Empty after clearSorting()
};

// A panel's rows
class CTuiFileList final : public CTuiRowList
{
public:
	CTuiFileList(const TRect& bounds, TScrollBar* verticalScrollBar) noexcept;

	struct Contents
	{
		std::vector<CFileSystemObject> items; // In any order
		QString listedFolder; // See fileListFolderPrefix()
		bool refreshesShownView = false; // The items are a newer listing of the view shown: unchanged rows keep their sort keys
		FileListSortField sortField = FileListSortField::Name; // This column stays shown however narrow the list is
		Qt::SortOrder sortOrder = Qt::AscendingOrder;
		QString nameFilter; // As SortedFileList::setNameFilter()
		std::vector<qulonglong> selectedItemHashes;
	};
	// The cursor goes to the row whose hash is cursorItemHash, or to fallbackRow (clamped to the rows) when no row has it.
	void setContents(Contents contents, qulonglong cursorItemHash, int fallbackRow);
	// Brings in added, changed and removed items, as SortedFileList::applyChanges().
	// The cursor goes to the row whose hash is cursorItemHash, or else stays on its row.
	void applyChanges(std::vector<CFileSystemObject> upserted, const std::vector<qulonglong>& removedHashes, const std::vector<qulonglong>& selectedItemHashes,
		qulonglong cursorItemHash);
	// Removes the rows and the selection. The screen keeps showing them until the next draw.
	void clearRowsKeepingScreen();
	// Draws the list that clearRowsKeepingScreen() emptied
	void showEmptyRows();
	[[nodiscard]] const CFileSystemObject* currentRow() const noexcept; // nullptr when there are no rows
	[[nodiscard]] std::optional<int> firstFileRow() const; // nullopt when no row is a file
	[[nodiscard]] const FolderContentsSummary& contentsSummary() const noexcept { return _list.contentsSummary(); } // The filter's hidden rows included

	void setSelectedItems(const std::vector<qulonglong>& itemHashes);
	[[nodiscard]] bool isSelected(qulonglong itemHash) const noexcept;
	// These folders' Size cells show the size in the column separators' colour: sizes still being calculated.
	// A folder missing from a later call keeps its last size until setContents(), applyChanges() or clearRowsKeepingScreen(), which bring the calculated one.
	void setProvisionalDirSizes(const std::vector<std::pair<qulonglong /*hash*/, uint64_t>>& sizes);

	// Called when the user moves the cursor to another row
	std::function<void(const CFileSystemObject& row)> onCursorMoved;

	void draw() override;

private:
	[[nodiscard]] int rowCount() const noexcept override;
	void cursorMovedByUser() override;
	// After the rows change: takes the selection, drops the provisional sizes and places the cursor as setContents() does
	void finishRowsChange(const std::vector<qulonglong>& selectedItemHashes, qulonglong cursorItemHash, bool cursorStaysOnItem, int fallbackRow);

private:
	NullSortedFileListObserver _listObserver;
	SortedFileList _list{ _listObserver };
	ankerl::unordered_dense::set<qulonglong, identity_hash> _selectedItemHashes;
	ankerl::unordered_dense::map<qulonglong, uint64_t, identity_hash> _provisionalDirSizes;
};
