#include "cfilelistview.h"

#include "delegate/cfilelistitemdelegate.h"
#include "filelistlook.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "math/math.hpp"
#include "utils/painterutils.h"


DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QDebug>
#include <QFont>
#include <QHeaderView>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QRegion>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStyleOptionViewItem>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

CFileListView::CFileListView(QWidget *parent) :
	QTreeView(parent),
	_itemDelegate(new CFileListItemDelegate{this})
{
	setMouseTracking(true);
	setItemDelegate(_itemDelegate);

	QHeaderView * headerView = header();
	assert_r(headerView);

	headerView->installEventFilter(this);
	assert_r(connect(headerView, &QHeaderView::sectionResized, this, &CFileListView::storeColumnLayoutFromHeader));
	assert_r(connect(headerView, &QHeaderView::sectionMoved, this, &CFileListView::storeColumnLayoutFromHeader));

	setRootIsDecorated(false);
}

void CFileListView::setShownAsActivePanel(const bool active)
{
	if (_shownAsActivePanel == active)
		return;

	_shownAsActivePanel = active;
	updateBackground();
	viewport()->update();
}

void CFileListView::updateBackground()
{
	QPalette listPalette; // no role set: each one follows the parent's
	if (const QColor& activeBackground = _itemDelegate->look().activeBackground; _shownAsActivePanel && activeBackground.isValid())
		listPalette.setColor(QPalette::Base, activeBackground);
	setPalette(listPalette);
}

void CFileListView::setInteraction(CFileListInteraction& interaction)
{
	_interaction = &interaction;
	interaction.attachView(*this);
}

std::optional<CFileListView::ColumnLayout> CFileListView::columnLayoutOf(const QHeaderView& header)
{
	if (header.count() != NumberOfColumns)
		return {};

	float totalWidth = 0.0f;
	for (int column = 0; column < NumberOfColumns; ++column)
		totalWidth += (float)header.sectionSize(column);
	if (totalWidth <= 0.0f)
		return {};

	ColumnLayout layout;
	for (int column = 0; column < NumberOfColumns; ++column)
		layout.widthShares[(size_t)column] = (float)header.sectionSize(column) / totalWidth;
	for (int visual = 0; visual < NumberOfColumns; ++visual)
		layout.visualOrder[(size_t)visual] = header.logicalIndex(visual);

	return layout;
}

const CFileListView::ColumnLayout& CFileListView::columnLayout() const
{
	return _columnLayout;
}

void CFileListView::applyColumnLayout(const ColumnLayout& layout)
{
	QHeaderView* headerView = header();
	assert_and_return_r(headerView->count() == NumberOfColumns, );

	_columnLayout = layout;

	const QScopedValueRollback guard{ _applyingColumnLayout, true };
	for (int visual = 0; visual < NumberOfColumns; ++visual)
		headerView->moveSection(headerView->visualIndex(layout.visualOrder[(size_t)visual]), visual);

	fitColumnsToWidth(headerView->width());
}

bool CFileListView::editingInProgress() const
{
	return (state() & QAbstractItemView::EditingState) != 0;
}

CFileListView::ScrollPosition CFileListView::scrollPosition() const
{
	ScrollPosition position;
	const int viewportHeight = viewport()->height();
	for (QModelIndex row = indexAt({ 0, 0 }); row.isValid(); row = indexBelow(row))
	{
		const int y = visualRect(row).top();
		if (y >= viewportHeight)
			break;

		position.visibleRows.emplace_back(row, y);
	}

	return position;
}

bool CFileListView::restoreScrollPosition(const ScrollPosition& position)
{
	executeDelayedItemsLayout(); // Updates the scroll bar's range to the rows changed since

	for (size_t i = 0, numRows = position.visibleRows.size(); i < numRows; ++i)
	{
		const auto& [row, y] = position.visibleRows[i];
		if (!row.isValid())
			continue;

		QScrollBar* scrollBar = verticalScrollBar();
		if (verticalScrollMode() == ScrollPerItem)
			scrollBar->setValue(row.row() - (int)i); // The value is the topmost row, which was i rows above this one
		else
			scrollBar->setValue(scrollBar->value() + visualRect(row).top() - y);

		return true;
	}

	return false;
}

void CFileListView::logTimeToNextPaint(std::chrono::steady_clock::time_point start)
{
	_timeToNextPaintStart = start;
}

void CFileListView::setColumnSeparatorsShown(const bool shown)
{
	_columnSeparatorsShown = shown;
	viewport()->update();
}

void CFileListView::setLook(const FileListLook& look)
{
	_itemDelegate->setLook(look);
	updateBackground();

	// Only the capitalization and the spacing are set: the rest of the font follows the list's
	QFont headerFont;
	if (look.uppercaseHeader)
	{
		headerFont.setCapitalization(QFont::AllUppercase);
		headerFont.setLetterSpacing(QFont::PercentageSpacing, 108.0);
	}
	header()->setFont(headerFont);

	scheduleDelayedItemsLayout(); // the row height depends on the look
	viewport()->update();
}

QAbstractItemView& CFileListView::itemView()
{
	return *this;
}

QModelIndex CFileListView::cursorTarget(const int key) const
{
	const int rowCount = model()->rowCount();
	const QModelIndex current = currentIndex();
	switch (key)
	{
	case Qt::Key_Down:
		if (!current.isValid())
			return model()->index(0, 0);
		return current.row() + 1 < rowCount ? model()->index(current.row() + 1, 0) : QModelIndex{};
	case Qt::Key_Up:
		if (!current.isValid())
			return model()->index(0, 0);
		return current.row() > 0 ? model()->index(current.row() - 1, 0) : QModelIndex{};
	case Qt::Key_Home:
		return model()->index(0, 0);
	case Qt::Key_End:
		return model()->index(rowCount - 1, 0);
	case Qt::Key_PageUp:
	case Qt::Key_PageDown:
	{
		const int numItemsVisible = numRowsVisible();
		if (!current.isValid() || numItemsVisible <= 0)
			return {};

		return model()->index(key == Qt::Key_PageUp ? std::max(current.row() - numItemsVisible, 0) : std::min(current.row() + numItemsVisible, rowCount - 1), 0);
	}
	default:
		return {};
	}
}

bool CFileListView::editItem(const QModelIndex& index, const EditTrigger trigger, QEvent* event)
{
	return edit(index, trigger, event);
}

void CFileListView::mousePressEvent(QMouseEvent *e)
{
	_interaction->mousePressEvent(*this, e, [this, e] { QTreeView::mousePressEvent(e); });
}

void CFileListView::mouseMoveEvent(QMouseEvent * e)
{
	_interaction->mouseMoveEvent(e);
	QTreeView::mouseMoveEvent(e);
}

void CFileListView::mouseReleaseEvent(QMouseEvent *event)
{
	_interaction->mouseReleaseEvent(*this, event);
	QTreeView::mouseReleaseEvent(event);
}

void CFileListView::startDrag(const Qt::DropActions supportedActions)
{
	QTreeView::startDrag(supportedActions);
	_interaction->restoreSelectionAfterDrag(*this);
}

void CFileListView::keyPressEvent(QKeyEvent *event)
{
	_interaction->keyPressEvent(*this, event, [this, event] { QTreeView::keyPressEvent(event); });
}

void CFileListView::keyReleaseEvent(QKeyEvent * event)
{
	_interaction->keyReleaseEvent(event);
	QTreeView::keyReleaseEvent(event);
}

void CFileListView::focusInEvent(QFocusEvent * event)
{
	QTreeView::focusInEvent(event);
	_interaction->focusIn();
}

void CFileListView::focusOutEvent(QFocusEvent * event)
{
	_interaction->focusOut();
	QTreeView::focusOutEvent(event);
}

bool CFileListView::focusNextPrevChild(const bool next)
{
	return _interaction->tabNavigationConsumed() || QTreeView::focusNextPrevChild(next);
}

bool CFileListView::edit(const QModelIndex & index, QAbstractItemView::EditTrigger trigger, QEvent * event)
{
	return QTreeView::edit(model()->index(index.row(), 0), trigger, event);
}

bool CFileListView::eventFilter(QObject* target, QEvent* event)
{
	QHeaderView * headerView = header();
	if (target == headerView && event->type() == QEvent::Resize && headerView->count() == NumberOfColumns)
		fitColumnsToWidth(static_cast<QResizeEvent*>(event)->size().width());

	return QTreeView::eventFilter(target, event);
}

void CFileListView::currentChanged(const QModelIndex& current, const QModelIndex& previous)
{
	QTreeView::currentChanged(current, previous);

	// The cursor spans the row, and its glow the rows beside it; the base class repaints only the two cells
	for (const QModelIndex& index : { previous, current })
	{
		if (index.isValid())
			viewport()->update(cursorRowUpdateRect(index));
	}
}

QRect CFileListView::cursorRowUpdateRect(const QModelIndex& index) const
{
	const QRect cell = visualRect(index);
	const int glow = _itemDelegate->look().cursorGlowRadius;
	return QRect{ 0, cell.y(), viewport()->width(), cell.height() }.adjusted(0, -glow, 0, glow);
}

void CFileListView::paintCursorGlow()
{
	const FileListLook& look = _itemDelegate->look();
	const QModelIndex current = currentIndex();
	if (look.cursorGlowRadius <= 0 || look.cursor != FileListLook::Cursor::Bar || !_shownAsActivePanel || !current.isValid())
		return;

	const QRect cell = visualRect(current);
	const QRect bar = _itemDelegate->rowFillRect(QRect{ 0, cell.y(), viewport()->width(), cell.height() });
	QPainterPath outline;
	outline.addRect(QRectF{ bar });

	QPainter painter{ viewport() };
	painter.setClipRegion(QRegion{ viewport()->rect() } - bar);
	paintGlow(painter, outline, activeCursorColor(look, palette()), look.cursorGlowRadius, 0.41);
}

void CFileListView::drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	const FileListLook& look = _itemDelegate->look();
	const FileListItemHighlight highlight = itemHighlight(look, option.palette, selectionModel()->isSelected(index), index.row() == currentIndex().row(), _shownAsActivePanel);
	paintItemHighlight(*painter, highlight, _itemDelegate->rowFillRect(QRect{ 0, option.rect.y(), viewport()->width(), option.rect.height() }), look.rowFillRadius);

	if (!highlight.text.isValid())
	{
		QTreeView::drawRow(painter, option, index);
		return;
	}

	// One text colour on the fill: every role the delegate picks a cell's text colour from is set to it
	QStyleOptionViewItem textOption = option;
	for (const QPalette::ColorRole role : { QPalette::Text, QPalette::HighlightedText, QPalette::PlaceholderText })
		textOption.palette.setColor(role, highlight.text);
	QTreeView::drawRow(painter, textOption, index);
}

void CFileListView::paintColumnSeparators(const QRect& area)
{
	static constexpr int dashLength = 5, dashPeriod = dashLength * 2;
	const FileListLook& look = _itemDelegate->look();
	QColor lineColor = look.separatorColor;
	if (!lineColor.isValid())
	{
		lineColor = palette().color(QPalette::Active, QPalette::Text);
		lineColor.setAlphaF(0.15f);
	}

	// The dashes start at multiples of dashPeriod in content coordinates: scrolling moves the painted pixels along with the content
	const int scrolledBy = verticalOffset();
	const int firstDashTop = (area.top() + scrolledBy) / dashPeriod * dashPeriod - scrolledBy;

	QPainter painter{ viewport() };
	const QHeaderView& headerView = *header();
	for (int visualColumn = 0; visualColumn < headerView.count() - 1; ++visualColumn)
	{
		const int column = headerView.logicalIndex(visualColumn);
		const int x = headerView.sectionViewportPosition(column) + headerView.sectionSize(column) - 1;
		if (x < area.left() || x > area.right())
			continue;

		if (!look.separatorsDashed)
		{
			painter.fillRect(QRect{ x, area.top(), 1, area.height() }, lineColor);
			continue;
		}

		for (int dashTop = firstDashTop; dashTop <= area.bottom(); dashTop += dashPeriod)
			painter.fillRect(QRect{ x, dashTop, 1, dashLength }, lineColor);
	}
}

int CFileListView::uniformRowHeight() const
{
	if (model() && model()->rowCount(rootIndex()) > 0)
		return rowHeight(model()->index(0, 0, rootIndex()));

	QStyleOptionViewItem option;
	initViewItemOption(&option);
	return _itemDelegate->sizeHint(option, {}).height();
}

void CFileListView::paintRowBandsAndLines(const QRect& area)
{
	const FileListLook& look = _itemDelegate->look();
	const bool bandsFilled = look.rowBandColor.isValid() && (_shownAsActivePanel || !look.rowBandsInActivePanelOnly);
	const bool strips = look.rowStripColor.isValid();
	const bool rowLines = look.rowSeparatorColor.isValid() || look.rowBandSeparatorColor.isValid();
	if (!bandsFilled && !strips && !rowLines && !look.marginLineColor.isValid())
		return;

	const int rowHeight = uniformRowHeight();
	assert_and_return_r(rowHeight > 0 && look.rowsPerBand > 0, );

	QPainter painter{ viewport() };
	const int width = viewport()->width(), fillHeight = rowHeight - (strips ? look.rowFillGap : 0);
	// Rows are counted in content coordinates: scrolling moves the painted pixels along with the content
	const int scrolledBy = verticalOffset();
	for (int row = (area.top() + scrolledBy) / rowHeight, top = row * rowHeight - scrolledBy; top <= area.bottom(); ++row, top += rowHeight)
	{
		const bool inFilledBand = bandsFilled && (row / look.rowsPerBand) % 2 != 0;
		if (inFilledBand || strips)
			painter.fillRect(QRect{ 0, top, width, fillHeight }, inFilledBand ? look.rowBandColor : look.rowStripColor);

		if (look.rowBandSeparatorColor.isValid() && (row + 1) % look.rowsPerBand == 0)
			painter.fillRect(QRect{ 0, top + rowHeight - look.rowBandSeparatorWidth, width, look.rowBandSeparatorWidth }, look.rowBandSeparatorColor);
		else if (look.rowSeparatorColor.isValid())
			painter.fillRect(QRect{ 0, top + rowHeight - 1, width, 1 }, look.rowSeparatorColor);
	}

	if (look.marginLineColor.isValid())
	{
		QStyleOptionViewItem nameCell;
		initViewItemOption(&nameCell);
		nameCell.rect = QRect{ header()->sectionViewportPosition(NameColumn), 0, header()->sectionSize(NameColumn), rowHeight };
		painter.fillRect(QRect{ _itemDelegate->marginLineX(nameCell), area.top(), 1, area.height() }, look.marginLineColor);
	}
}

void CFileListView::paintEvent(QPaintEvent* event)
{
	// Before the rows: their selection and cursor fills cover the bands and the lines
	paintRowBandsAndLines(event->rect());
	if (_columnSeparatorsShown)
		paintColumnSeparators(event->rect());

	QTreeView::paintEvent(event);
	paintCursorGlow();

	if (!_timeToNextPaintStart)
		return;

	const auto start = *std::exchange(_timeToNextPaintStart, std::nullopt);
	const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	if (elapsedMs >= 100)
		qInfo() << "Displaying" << model()->rowCount() << "items took" << elapsedMs << "ms";
}

int CFileListView::numRowsVisible() const
{
	const auto viewportRect = viewport()->rect();
	const auto topIndex = indexAt(QPoint{ 10, viewportRect.top() + 1 });
	const auto bottomIndex = indexAt(QPoint{ 10, viewportRect.bottom() - 1 });

	if (!topIndex.isValid())
	{
		assert_r(!bottomIndex.isValid());
		return 0;
	}

	return bottomIndex.isValid() ? bottomIndex.row() - topIndex.row() : model()->rowCount() - topIndex.row();
}

void CFileListView::fitColumnsToWidth(int width)
{
	float totalShare = 0.0f;
	for (const float share : _columnLayout.widthShares)
		totalShare += share;
	if (width <= 0 || totalShare <= 0.0f)
		return;

	const QScopedValueRollback guard{ _applyingColumnLayout, true };
	// Rounding the running total, not each size: the sizes then always sum to width
	float runningShare = 0.0f;
	int previousEdge = 0;
	for (int column = 0; column < NumberOfColumns; ++column)
	{
		runningShare += _columnLayout.widthShares[(size_t)column];
		const int edge = Math::round<int>((float)width * runningShare / totalShare);
		header()->resizeSection(column, edge - previousEdge);
		previousEdge = edge;
	}
}

void CFileListView::storeColumnLayoutFromHeader()
{
	if (_applyingColumnLayout)
		return;

	if (const auto layout = columnLayoutOf(*header()))
		_columnLayout = *layout;
}
