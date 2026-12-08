#include "cfilelistinteraction.h"

#include "ifilelistview.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QGuiApplication>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <optional>

void CFileListInteraction::attachView(IFileListView& view)
{
	assert_r(connect(&view.itemView(), &QAbstractItemView::doubleClicked, this, &CFileListInteraction::onDoubleClicked));
}

void CFileListInteraction::addEventObserver(FileListViewEventObserver* observer)
{
	_eventObservers.push_back(observer);
}

void CFileListInteraction::moveCursorToItem(QAbstractItemView& view, const QModelIndex& index, bool invertSelection)
{
	QItemSelectionModel* selectionModel = view.selectionModel();
	if (index.isValid() && selectionModel->model()->hasIndex(index.row(), index.column()))
	{
		const QModelIndex normalizedTargetIndex = view.model()->index(index.row(), index.column()); // There was some problem with using the index directly, like it was from the wrong model or something
		const QModelIndex currentIdx = view.currentIndex();
		if (invertSelection && currentIdx.isValid())
		{
			for (int row = std::min(currentIdx.row(), normalizedTargetIndex.row()), endRow = std::max(currentIdx.row(), normalizedTargetIndex.row()); row <= endRow; ++row)
				selectionModel->setCurrentIndex(view.model()->index(row, 0), (_shiftPressedItemSelected ? QItemSelectionModel::Deselect : QItemSelectionModel::Select) | QItemSelectionModel::Rows);
		}

		selectionModel->setCurrentIndex(normalizedTargetIndex, QItemSelectionModel::Current | QItemSelectionModel::Rows);
		view.scrollTo(normalizedTargetIndex);
	}
}

void CFileListInteraction::modelAboutToBeReset()
{
	_currentItemBeforeMouseClick = QModelIndex();
	_singleMouseClickValid = false;
}

void CFileListInteraction::onDoubleClicked(const QModelIndex& index)
{
	_currentItemBeforeMouseClick = QModelIndex();
	_singleMouseClickValid = false;

	for (FileListViewEventObserver* observer : _eventObservers)
	{
		if (observer->fileListReturnPressOrDoubleClickPerformed(index))
			break;
	}
}

// For controlling selection
void CFileListInteraction::mousePressEvent(IFileListView& view, QMouseEvent* event, const std::function<void()>& baseHandler)
{
	QItemSelectionModel* selectionModel = view.itemView().selectionModel();
	_singleMouseClickValid = !_singleMouseClickValid && event->modifiers() == Qt::NoModifier;
	_currentItemBeforeMouseClick = view.itemView().currentIndex();
	_selectionBeforeMousePress = selectionModel->selection();
	const bool selectionWasEmpty = selectionModel->selectedRows().empty();

	// Always let Qt process this event
	baseHandler();

	if (_currentItemShouldBeSelectedOnMouseClick && event->modifiers() == Qt::ControlModifier && selectionWasEmpty && _currentItemBeforeMouseClick.isValid())
	{
		_currentItemShouldBeSelectedOnMouseClick = false;
		selectionModel->select(_currentItemBeforeMouseClick, QItemSelectionModel::Rows | QItemSelectionModel::Select);
	}
}

void CFileListInteraction::mouseMoveEvent(QMouseEvent* event)
{
	if (_singleMouseClickValid && (event->pos() - _singleMouseClickPos).manhattanLength() > 15)
	{
		_singleMouseClickValid = false;
		_currentItemBeforeMouseClick = QModelIndex();
	}
}

void CFileListInteraction::mouseReleaseEvent(IFileListView& view, QMouseEvent* event)
{
	_selectionBeforeMousePress.clear();

	QAbstractItemView& itemView = view.itemView();
	if (event->button() == Qt::RightButton)
	{
		// Selecting an item that was clicked upon
		const auto index = itemView.indexAt(event->pos());
		if (!index.isValid())
			itemView.clearSelection(); // clearing selection if there wasn't any item under cursor

		// Calling a context menu
		emit contextMenuRequested();
	}
	else if (event->button() == Qt::LeftButton)
	{
		const QModelIndex itemClicked = itemView.indexAt(event->pos());
		if (_currentItemBeforeMouseClick == itemClicked && _singleMouseClickValid && event->modifiers() == Qt::NoModifier)
		{
			_singleMouseClickPos = event->pos();
			QTimer::singleShot(QApplication::doubleClickInterval() + 50, &itemView, [this, &view, &itemView, clickedModel = QPointer{ itemView.model() }]() {
				if (!_singleMouseClickValid)
					return;

				// A tab or view switch since the click leaves the clicked item off screen; a view off screen has no model
				if (clickedModel && itemView.model() == clickedModel)
					view.editItem(itemView.model()->index(itemView.currentIndex().row(), 0), QAbstractItemView::AllEditTriggers, nullptr);
				_currentItemBeforeMouseClick = QModelIndex();
				_singleMouseClickValid = false;
			});
		}

		// Bug fix for #49 - preventing item selection with a single LMB click
		if (event->modifiers() == Qt::NoModifier && itemClicked.isValid())
			itemView.selectionModel()->clearSelection();
	}
	else if (event->button() == Qt::MiddleButton)
	{
		const QModelIndex itemClicked = itemView.indexAt(event->pos());
		if (itemClicked.isValid())
			emit itemMiddleClicked(itemClicked);
	}
}

void CFileListInteraction::restoreSelectionAfterDrag(QAbstractItemView& view)
{
	view.selectionModel()->select(_selectionBeforeMousePress, QItemSelectionModel::ClearAndSelect);
	_selectionBeforeMousePress.clear();
}

// For managing selection and cursor
void CFileListInteraction::keyPressEvent(IFileListView& view, QKeyEvent* event, const std::function<void()>& baseHandler)
{
	QAbstractItemView& itemView = view.itemView();
	const int key = event->key();
	const std::optional<QModelIndex> cursorTarget = view.cursorTarget(key);
	const bool navigationKey = cursorTarget.has_value();

	if (key == Qt::Key_Control)
		_currentItemShouldBeSelectedOnMouseClick = true;

	if (navigationKey)
	{
		if ((event->modifiers() & ~Qt::KeypadModifier & ~Qt::ShiftModifier) == Qt::NoModifier)
		{
			moveCursorToItem(itemView, *cursorTarget, (event->modifiers() & Qt::ShiftModifier) != 0);
			event->accept();
			return;
		}
	}
	else if (key == Qt::Key_Return || key == Qt::Key_Enter)
	{
		const auto modifiers = event->modifiers() & ~Qt::KeypadModifier;
		if (modifiers == Qt::NoModifier)
		{
			bool returnPressConsumed = false;
			for (FileListViewEventObserver* observer : _eventObservers)
			{
				returnPressConsumed = observer->fileListReturnPressed();
				if (returnPressConsumed)
					break;
			}

			if (!returnPressConsumed)
				for (FileListViewEventObserver* observer : _eventObservers)
				{
					if (itemView.currentIndex().isValid())
					{
						returnPressConsumed = observer->fileListReturnPressOrDoubleClickPerformed(itemView.currentIndex());
						if (returnPressConsumed)
							break;
					}
				}
		}
		else if (modifiers == Qt::ControlModifier)
			emit ctrlEnterPressed();
		else if (modifiers == (Qt::ControlModifier | Qt::ShiftModifier))
			emit ctrlShiftEnterPressed();

		return;
	}
	else if (key == Qt::Key_Shift)
	{
		_shiftPressedItemSelected = itemView.currentIndex().isValid() ? itemView.selectionModel()->isSelected(itemView.currentIndex()) : false;
		emit shiftStateChanged(true);
	}
#ifdef __APPLE__ // TODO: Probably a Qt bug; remove this code when it's fixed
	else if (key == Qt::Key_F2 && event->modifiers() == Qt::NoModifier)
	{
		view.editItem(itemView.currentIndex(), QAbstractItemView::EditKeyPressed, event);
	}
#endif
	else
		emit keyPressed(event->text(), key, event->modifiers());

	baseHandler();

#ifdef __linux__
	// FIXME: find out why this hack is necessary
	if (navigationKey && (event->modifiers() & Qt::ShiftModifier) != 0)
		itemView.scrollTo(itemView.currentIndex());
#endif
}

void CFileListInteraction::keyReleaseEvent(QKeyEvent* event)
{
	if (event->key() == Qt::Key_Control)
		_currentItemShouldBeSelectedOnMouseClick = false;
	else if (event->key() == Qt::Key_Shift)
	{
		_shiftPressedItemSelected = false;
		emit shiftStateChanged(false);
	}
}

void CFileListInteraction::focusIn()
{
	// Shift may have been pressed or released while a dialog (or another window) held focus and no key event reached us, so re-sync the captions with the live state.
	emit shiftStateChanged((QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier) != 0);
}

void CFileListInteraction::focusOut()
{
	emit shiftStateChanged(false);
}

bool CFileListInteraction::tabNavigationConsumed()
{
	for (FileListViewEventObserver* observer : _eventObservers)
	{
		if (observer->fileListTabNavigation())
			return true;
	}

	return false;
}
