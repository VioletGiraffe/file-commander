#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QPersistentModelIndex>
#include <QPoint>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class CFileListInteraction;
struct FileListLook;

// A view of a panel's file list, as the panel and the panel's CFileListInteraction use it
class IFileListView
{
public:
	[[nodiscard]] virtual QAbstractItemView& itemView() = 0;

	// Required before the view receives input or focus. The interaction must outlive the view.
	virtual void setInteraction(CFileListInteraction& interaction) = 0;
	// Where a navigation key moves the cursor in the view's layout; an invalid index for nowhere. Empty for a key the view doesn't navigate with.
	[[nodiscard]] virtual std::optional<QModelIndex> cursorTarget(int key) const = 0;
	// QAbstractItemView::edit(), which is protected there
	virtual bool editItem(const QModelIndex& index, QAbstractItemView::EditTrigger trigger, QEvent* event) = 0;
	[[nodiscard]] virtual bool editingInProgress() const = 0;

	struct ScrollPosition
	{
		// The items on screen in model order, with the viewport position of each one's top left corner
		std::vector<std::pair<QPersistentModelIndex, QPoint>> visibleItems;
	};
	[[nodiscard]] virtual ScrollPosition scrollPosition() const = 0;
	// Scrolls the first of the items that is still in the model back to where it was on screen, along the axis the view scrolls on.
	// False if none is: a model reset leaves none.
	virtual bool restoreScrollPosition(const ScrollPosition& position) = 0;

	// Runs the callback once, at the end of the view's next paint
	virtual void callAfterNextPaint(std::function<void()> callback) = 0;

	// The shape of the items
	virtual void setLook(const FileListLook& look) = 0;
	// The active panel's cursor is filled and outlined in the accent colour; the other panel's is a faint outline.
	// Not derived from keyboard focus: the active panel stays active while the command line or a dialog has it.
	virtual void setShownAsActivePanel(bool active) = 0;

protected:
	~IFileListView() = default;
};
