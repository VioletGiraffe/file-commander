#include "cfilelistviewbase.h"

#include "cfilelistinteraction.h"
#include "delegate/cfilelistdelegatebase.h"
#include "filelistlook.h"


// Submodule includes
#include "utils/painterutils.h"


DISABLE_COMPILER_WARNINGS
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QRegion>
#include <QScrollBar>
RESTORE_COMPILER_WARNINGS

#include <utility>

template <class QtView>
CFileListViewBase<QtView>::CFileListViewBase(QWidget* parent) :
	QtView(parent)
{
	this->setMouseTracking(true);
}

template <class QtView>
QAbstractItemView& CFileListViewBase<QtView>::itemView()
{
	return *this;
}

template <class QtView>
void CFileListViewBase<QtView>::setInteraction(CFileListInteraction& interaction)
{
	_interaction = &interaction;
	interaction.attachView(*this);
}

template <class QtView>
bool CFileListViewBase<QtView>::editItem(const QModelIndex& index, const QAbstractItemView::EditTrigger trigger, QEvent* event)
{
	return edit(index, trigger, event);
}

template <class QtView>
bool CFileListViewBase<QtView>::editingInProgress() const
{
	return (this->state() & QAbstractItemView::EditingState) != 0;
}

template <class QtView>
IFileListView::ScrollPosition CFileListViewBase<QtView>::scrollPosition() const
{
	ScrollPosition position;
	const QAbstractItemModel* const model = this->model();
	if (!model) // The view not on screen has none
		return position;

	const bool horizontal = scrollOrientation() == Qt::Horizontal;
	const int viewportEnd = horizontal ? this->viewport()->width() : this->viewport()->height();
	for (int row = this->indexAt({ 0, 0 }).row(), rowCount = model->rowCount(); row >= 0 && row < rowCount; ++row)
	{
		const QModelIndex index = model->index(row, 0);
		const QPoint topLeft = this->visualRect(index).topLeft();
		if ((horizontal ? topLeft.x() : topLeft.y()) >= viewportEnd)
			break;

		position.visibleItems.emplace_back(index, topLeft);
	}

	return position;
}

template <class QtView>
bool CFileListViewBase<QtView>::restoreScrollPosition(const ScrollPosition& position)
{
	this->executeDelayedItemsLayout(); // Updates the scroll bar's range to the items changed since

	const bool horizontal = scrollOrientation() == Qt::Horizontal;
	for (size_t i = 0, numItems = position.visibleItems.size(); i < numItems; ++i)
	{
		const auto& [item, topLeft] = position.visibleItems[i];
		if (!item.isValid())
			continue;

		QScrollBar* scrollBar = horizontal ? this->horizontalScrollBar() : this->verticalScrollBar();
		if ((horizontal ? this->horizontalScrollMode() : this->verticalScrollMode()) == QAbstractItemView::ScrollPerItem)
			scrollBar->setValue(item.row() - (int)i); // The value is the topmost row, which was i rows above this one
		else
		{
			const QPoint offset = this->visualRect(item).topLeft() - topLeft;
			scrollBar->setValue(scrollBar->value() + (horizontal ? offset.x() : offset.y()));
		}

		return true;
	}

	return false;
}

template <class QtView>
Qt::Orientation CFileListViewBase<QtView>::scrollOrientation() const
{
	return Qt::Vertical;
}

template <class QtView>
void CFileListViewBase<QtView>::callAfterNextPaint(std::function<void()> callback)
{
	_afterNextPaint.push_back(std::move(callback));
}

template <class QtView>
void CFileListViewBase<QtView>::setLook(const FileListLook& look)
{
	fileListDelegate().setLook(look);
	updateBackground();
	this->scheduleDelayedItemsLayout();
	this->viewport()->update();
}

template <class QtView>
void CFileListViewBase<QtView>::setShownAsActivePanel(const bool active)
{
	if (_shownAsActivePanel == active)
		return;

	_shownAsActivePanel = active;
	updateBackground();
	this->viewport()->update();
}

template <class QtView>
bool CFileListViewBase<QtView>::shownAsActivePanel() const
{
	return _shownAsActivePanel;
}

template <class QtView>
void CFileListViewBase<QtView>::paintUnderItems(const QRect& /*area*/)
{
}

template <class QtView>
void CFileListViewBase<QtView>::execDrag(const Qt::DropActions supportedActions)
{
	QtView::startDrag(supportedActions);
}

template <class QtView>
void CFileListViewBase<QtView>::updateBackground()
{
	QPalette listPalette; // no role set: each one follows the parent's
	if (const QColor& activeBackground = fileListDelegate().look().activeBackground; _shownAsActivePanel && activeBackground.isValid())
		listPalette.setColor(QPalette::Base, activeBackground);
	this->setPalette(listPalette);
}

template <class QtView>
void CFileListViewBase<QtView>::mousePressEvent(QMouseEvent* event)
{
	_interaction->mousePressEvent(*this, event, [this, event] { QtView::mousePressEvent(event); });
}

template <class QtView>
void CFileListViewBase<QtView>::mouseMoveEvent(QMouseEvent* event)
{
	_interaction->mouseMoveEvent(event);
	QtView::mouseMoveEvent(event);
}

template <class QtView>
void CFileListViewBase<QtView>::mouseReleaseEvent(QMouseEvent* event)
{
	_interaction->mouseReleaseEvent(*this, event);
	QtView::mouseReleaseEvent(event);
}

template <class QtView>
void CFileListViewBase<QtView>::startDrag(const Qt::DropActions supportedActions)
{
	execDrag(supportedActions);
	_interaction->restoreSelectionAfterDrag(*this);
}

template <class QtView>
void CFileListViewBase<QtView>::keyPressEvent(QKeyEvent* event)
{
	_interaction->keyPressEvent(*this, event, [this, event] { QtView::keyPressEvent(event); });
}

template <class QtView>
void CFileListViewBase<QtView>::keyReleaseEvent(QKeyEvent* event)
{
	_interaction->keyReleaseEvent(event);
	QtView::keyReleaseEvent(event);
}

template <class QtView>
void CFileListViewBase<QtView>::focusInEvent(QFocusEvent* event)
{
	QtView::focusInEvent(event);
	_interaction->focusIn();
}

template <class QtView>
void CFileListViewBase<QtView>::focusOutEvent(QFocusEvent* event)
{
	_interaction->focusOut();
	QtView::focusOutEvent(event);
}

template <class QtView>
bool CFileListViewBase<QtView>::focusNextPrevChild(const bool next)
{
	return _interaction->tabNavigationConsumed() || QtView::focusNextPrevChild(next);
}

template <class QtView>
bool CFileListViewBase<QtView>::edit(const QModelIndex& index, const QAbstractItemView::EditTrigger trigger, QEvent* event)
{
	return QtView::edit(this->model()->index(index.row(), 0), trigger, event);
}

template <class QtView>
void CFileListViewBase<QtView>::currentChanged(const QModelIndex& current, const QModelIndex& previous)
{
	QtView::currentChanged(current, previous);

	// The cursor's fill and glow reach beyond the item's cells, which are all the base class repaints
	for (const QModelIndex& index : { previous, current })
	{
		if (index.isValid())
			this->viewport()->update(cursorUpdateRect(index));
	}
}

template <class QtView>
QRect CFileListViewBase<QtView>::cursorUpdateRect(const QModelIndex& index) const
{
	const int glow = fileListDelegate().look().cursorGlowRadius;
	return itemFillRect(index).adjusted(-glow, -glow, glow, glow);
}

template <class QtView>
void CFileListViewBase<QtView>::paintCursorGlow()
{
	const FileListLook& look = fileListDelegate().look();
	const QModelIndex current = this->currentIndex();
	if (look.cursorGlowRadius <= 0 || look.cursor != FileListLook::Cursor::Bar || !_shownAsActivePanel || !current.isValid())
		return;

	const QRect fill = itemFillRect(current);
	QPainterPath outline;
	outline.addRect(QRectF{ fill });

	QPainter painter{ this->viewport() };
	painter.setClipRegion(QRegion{ this->viewport()->rect() } - fill);
	paintGlow(painter, outline, activeCursorColor(look, this->palette()), look.cursorGlowRadius, 0.41);
}

template <class QtView>
void CFileListViewBase<QtView>::paintEvent(QPaintEvent* event)
{
	// Before the items: their selection and cursor fills cover what is painted under them
	paintUnderItems(event->rect());
	QtView::paintEvent(event);
	paintCursorGlow();

	for (const std::function<void()>& callback : std::exchange(_afterNextPaint, {}))
		callback();
}

template class CFileListViewBase<QTreeView>;
template class CFileListViewBase<QListView>;
