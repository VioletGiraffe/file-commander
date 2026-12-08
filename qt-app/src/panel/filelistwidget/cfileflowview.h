#pragma once

#include "cfilelistviewbase.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QListView>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <optional>

class CFileBriefDelegate;
class CFileThumbnailDelegate;
class QDropEvent;

// The thumbnail and brief views of a panel's file list. The items flow in lines, stretched to fill the width.
class CFileFlowView final : public CFileListViewBase<QListView>
{
	Q_OBJECT

public:
	enum class Arrangement {
		Tiles, // A thumbnail and the name under it per item; the lines are rows of tiles, scrolling vertically
		Brief  // An icon and the name beside it per item; the lines are columns, scrolling horizontally
	};

	explicit CFileFlowView(QWidget* parent = nullptr);

	void setArrangement(Arrangement arrangement);

	void setLook(const FileListLook& look) override;
	[[nodiscard]] std::optional<QModelIndex> cursorTarget(int key) const override;

protected:
	[[nodiscard]] CFileListDelegateBase& fileListDelegate() const override;
	[[nodiscard]] QRect itemFillRect(const QModelIndex& index) const override;
	[[nodiscard]] Qt::Orientation scrollOrientation() const override;
	// Brief without an icon size: the details view's small icons, where QListView defaults to the larger list view icons
	void initViewItemOption(QStyleOptionViewItem* option) const override;
	// The image is the item the drag started on, with the number of items dragged
	void execDrag(Qt::DropActions supportedActions) override;

	// Goes to the model: QListView's own handling moves the dragged rows within the view
	void dropEvent(QDropEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	// Sets the grid's cells from the viewport's width, the icon size, the font and the look
	void fitItemsToWidth();
	// Runs relayout, then scrolls the cursor's item, or else the first item on screen, back to where it was on screen
	void keepPositionThrough(const std::function<void()>& relayout);
	// Of the items as laid out: the items in the first line
	[[nodiscard]] int itemsPerLine() const;
	[[nodiscard]] QPixmap dragPixmap(const QModelIndex& index, qsizetype itemCount);

private:
	CFileThumbnailDelegate* _tileDelegate;
	CFileBriefDelegate* _briefDelegate;
	Arrangement _arrangement = Arrangement::Tiles;
};
