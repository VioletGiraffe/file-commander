#include "cfilelistviewbase.h"

#include "cfilelistinteraction.h"
#include "delegate/cfilelistdelegatebase.h"
#include "filelistlook.h"


// Submodule includes
#include "utils/painterutils.h"


DISABLE_COMPILER_WARNINGS
#include <QDebug>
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

	const int viewportHeight = this->viewport()->height();
	for (int row = this->indexAt({ 0, 0 }).row(), rowCount = model->rowCount(); row >= 0 && row < rowCount; ++row)
	{
		const QModelIndex index = model->index(row, 0);
		const int y = this->visualRect(index).top();
		if (y >= viewportHeight)
			break;

		position.visibleItems.emplace_back(index, y);
	}

	return position;
}

template <class QtView>
bool CFileListViewBase<QtView>::restoreScrollPosition(const ScrollPosition& position)
{
	this->executeDelayedItemsLayout(); // Updates the scroll bar's range to the items changed since

	for (size_t i = 0, numItems = position.visibleItems.size(); i < numItems; ++i)
	{
		const auto& [item, y] = position.visibleItems[i];
		if (!item.isValid())
			continue;

		QScrollBar* scrollBar = this->verticalScrollBar();
		if (this->verticalScrollMode() == QAbstractItemView::ScrollPerItem)
			scrollBar->setValue(item.row() - (int)i); // The value is the topmost row, which was i rows above this one
		else
			scrollBar->setValue(scrollBar->value() + this->visualRect(item).top() - y);

		return true;
	}

	return false;
}

template <class QtView>
void CFileListViewBase<QtView>::logTimeToNextPaint(const std::chrono::steady_clock::time_point start)
{
	_timeToNextPaintStart = start;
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

	if (!_timeToNextPaintStart)
		return;

	const auto start = *std::exchange(_timeToNextPaintStart, std::nullopt);
	const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	if (elapsedMs >= 100)
		qInfo() << "Displaying" << this->model()->rowCount() << "items took" << elapsedMs << "ms";
}

template class CFileListViewBase<QTreeView>;
template class CFileListViewBase<QListView>;
