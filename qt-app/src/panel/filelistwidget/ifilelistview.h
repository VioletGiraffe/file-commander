#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QPersistentModelIndex>
RESTORE_COMPILER_WARNINGS

#include <chrono>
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
		// The items on screen in model order, with the viewport y of each
		std::vector<std::pair<QPersistentModelIndex, int>> visibleItems;
	};
	[[nodiscard]] virtual ScrollPosition scrollPosition() const = 0;
	// Scrolls the first of the items that is still in the model back to where it was on screen. False if none is: a model reset leaves none.
	virtual bool restoreScrollPosition(const ScrollPosition& position) = 0;

	// Logs the time from start to the end of the next paint if it reaches 100 ms
	virtual void logTimeToNextPaint(std::chrono::steady_clock::time_point start) = 0;

	// The shape of the items
	virtual void setLook(const FileListLook& look) = 0;
	// The active panel's cursor is filled and outlined in the accent colour; the other panel's is a faint outline.
	// Not derived from keyboard focus: the active panel stays active while the command line or a dialog has it.
	virtual void setShownAsActivePanel(bool active) = 0;

protected:
	~IFileListView() = default;
};
