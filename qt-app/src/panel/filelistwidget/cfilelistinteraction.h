#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QItemSelection>
#include <QObject>
#include <QPersistentModelIndex>
#include <QPoint>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <vector>

// Qt signals/slots system doesn't apply here because there should be a list of observers, and the signal shall not go further once it's been consumed by a listener

struct FileListViewEventObserver {
	virtual ~FileListViewEventObserver() = default;

	virtual bool fileListReturnPressed() = 0;
	virtual bool fileListReturnPressOrDoubleClickPerformed(const QModelIndex& index) = 0;
	// Tab or Shift+Tab out of the list. Unconsumed: focus moves along the window's focus chain.
	virtual bool fileListTabNavigation() { return false; }
};

struct FileListReturnPressedObserver : FileListViewEventObserver {
	inline bool fileListReturnPressOrDoubleClickPerformed(const QModelIndex&) override { return false; }
};

struct FileListReturnPressOrDoubleClickObserver : FileListViewEventObserver {
	inline bool fileListReturnPressed() override { return false; }
};

class QKeyEvent;
class QMouseEvent;

// The orthodox selection gestures and keys of a panel's file list, the same in each view of it.
// A view calls the handlers here from its own handlers of the same events, before its base class's unless stated otherwise.
class CFileListInteraction final : public QObject
{
	Q_OBJECT

public:
	// Implemented by each view of the file list
	class View
	{
	public:
		[[nodiscard]] virtual QAbstractItemView& itemView() = 0;
		// Where a navigation key (arrows, Page Up/Down, Home, End) moves the cursor in the view's layout; invalid for nowhere
		[[nodiscard]] virtual QModelIndex cursorTarget(int key) const = 0;
		// QAbstractItemView::edit(), which is protected there
		virtual bool editItem(const QModelIndex& index, QAbstractItemView::EditTrigger trigger, QEvent* event) = 0;

	protected:
		~View() = default;
	};

	// Called by each view as it starts passing its events here
	void attachView(View& view);
	void addEventObserver(FileListViewEventObserver* observer);

	// Preserves the item's selection state. invertSelection: also inverts the selection of the rows from the cursor's to index's.
	void moveCursorToItem(QAbstractItemView& view, const QModelIndex& index, bool invertSelection = false);

	void modelAboutToBeReset();

	// baseHandler: the view's base class handler, run in between
	void mousePressEvent(View& view, QMouseEvent* event, const std::function<void()>& baseHandler);
	void mouseMoveEvent(QMouseEvent* event);
	// For showing the context menu and managing single click actions
	void mouseReleaseEvent(View& view, QMouseEvent* event);
	// After the base class's startDrag(), which returns when the drop or cancellation ends the drag.
	// Leaves the selection as the press found it: the press can select the dragged item, and the release that clears it goes to the drop target.
	void restoreSelectionAfterDrag(QAbstractItemView& view);
	// baseHandler: the view's base class handler, run for the keys not handled here
	void keyPressEvent(View& view, QKeyEvent* event, const std::function<void()>& baseHandler);
	void keyReleaseEvent(QKeyEvent* event);
	// After the base class's focusInEvent().
	// Keep the bottom command buttons' Shift captions in sync across focus changes, when key events aren't delivered here (e. g. while a dialog spawned by a command is open)
	void focusIn();
	void focusOut();
	// Tab or Shift+Tab out of the view. False: the view moves the focus as usual.
	[[nodiscard]] bool tabNavigationConsumed();

signals:
	void contextMenuRequested();
	void ctrlEnterPressed();
	void ctrlShiftEnterPressed();
	void itemMiddleClicked(const QModelIndex& index);
	void keyPressed(QString keyText, int key, Qt::KeyboardModifiers modifiers);
	void shiftStateChanged(bool shiftPressed);

private:
	void onDoubleClicked(const QModelIndex& index);

private:
	std::vector<FileListViewEventObserver*> _eventObservers;

	QPersistentModelIndex _currentItemBeforeMouseClick;
	QItemSelection        _selectionBeforeMousePress; // Held only from a press until its release or drag
	QPoint                _singleMouseClickPos;
	bool                  _singleMouseClickValid = false;
	bool                  _shiftPressedItemSelected = false;
	bool                  _currentItemShouldBeSelectedOnMouseClick = false;
};
