#pragma once

#include "cfilelistviewbase.h"
#include "panel/columns.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QTreeView>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <optional>

class CFileDetailsDelegate;
class QHeaderView;
// The details view of a panel's file list: a row per item, a column per property
class CFileDetailsView final : public CFileListViewBase<QTreeView>
{
	Q_OBJECT

public:
	explicit CFileDetailsView(QWidget *parent = nullptr);

	// Column widths and order, independent of the view's width
	struct ColumnLayout
	{
		std::array<float, NumberOfColumns> widthShares = { 0.52f, 0.135f, 0.143f, 0.2f }; // By logical column; need not sum to 1
		std::array<int, NumberOfColumns> visualOrder = { NameColumn, ExtColumn, SizeColumn, DateColumn }; // The logical column at each visual position
	};
	// Empty unless the header has every column and a non-zero total width
	[[nodiscard]] static std::optional<ColumnLayout> columnLayoutOf(const QHeaderView& header);
	[[nodiscard]] const ColumnLayout& columnLayout() const;
	// Requires a model: the header has no sections before. The column widths follow the header's width from here on.
	void applyColumnLayout(const ColumnLayout& layout);

	// Faint vertical lines between the columns
	void setColumnSeparatorsShown(bool shown);

	void setLook(const FileListLook& look) override;
	[[nodiscard]] std::optional<QModelIndex> cursorTarget(int key) const override;

protected:
	[[nodiscard]] CFileListDelegateBase& fileListDelegate() const override;
	// The row's band, inset by the look
	[[nodiscard]] QRect itemFillRect(const QModelIndex& index) const override;
	// The column separators, and the look's row bands, row lines and margin line, over the viewport's whole height
	void paintUnderItems(const QRect& area) override;

	bool eventFilter(QObject* target, QEvent* event) override;

	// Paints the selection and the cursor behind the row's cells
	void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
	[[nodiscard]] int numRowsVisible() const;

	// Sets the section sizes from _columnLayout's shares, summing to width
	void fitColumnsToWidth(int width);
	// Records a resize or move the user made in the header
	void storeColumnLayoutFromHeader();

	// Along the right edge of every column but the last, over the viewport's whole height. Only called while painting.
	void paintColumnSeparators(const QRect& area);
	// The look's row bands, row lines and margin line, over the viewport's whole height. Only called while painting.
	void paintRowBandsAndLines(const QRect& area);
	// Of the first row, which every row shares; of a row without content while the list is empty
	[[nodiscard]] int uniformRowHeight() const;

private:
	CFileDetailsDelegate*               _itemDelegate;

	ColumnLayout                        _columnLayout; // The section sizes are fitted to it; only the user's header edits update it from them

	bool                                _applyingColumnLayout = false; // Keeps storeColumnLayoutFromHeader() from recording this view's own changes
	bool                                _columnSeparatorsShown = true;
};
