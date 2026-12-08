#pragma once

#include "cfilelistviewbase.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QListView>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <optional>

class CFileThumbnailDelegate;
class QDropEvent;
// The thumbnail view of a panel's file list: a tile per item, the tiles stretched to fill the width, the rows of tiles scrolling vertically
class CFileThumbnailView final : public CFileListViewBase<QListView>
{
	Q_OBJECT

public:
	explicit CFileThumbnailView(QWidget* parent = nullptr);

	void setLook(const FileListLook& look) override;
	[[nodiscard]] std::optional<QModelIndex> cursorTarget(int key) const override;

protected:
	[[nodiscard]] CFileListDelegateBase& fileListDelegate() const override;
	[[nodiscard]] QRect itemFillRect(const QModelIndex& index) const override;
	// The image is one tile, scaled down, with the number of items dragged
	void execDrag(Qt::DropActions supportedActions) override;

	// Goes to the model: QListView's own handling moves the dragged rows within the view
	void dropEvent(QDropEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	// Sets the grid's cells from the viewport's width, the icon size, the font and the look
	void fitTilesToWidth();
	// Runs relayout, then scrolls the cursor's tile, or else the first tile on screen, back to where it was on screen
	void keepPositionThrough(const std::function<void()>& relayout);
	// Of the tiles as laid out: the tiles in the first row
	[[nodiscard]] int columnCount() const;
	[[nodiscard]] QPixmap dragPixmap(const QModelIndex& index, qsizetype itemCount);

private:
	CFileThumbnailDelegate* _tileDelegate;
};
