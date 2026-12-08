#include "cfileflowview.h"

#include "delegate/cfilebriefdelegate.h"
#include "delegate/cfilethumbnaildelegate.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QDrag>
#include <QFont>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QScrollBar>
#include <QStyleOptionViewItem>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

namespace {

// In the top right corner
void paintItemCountBadge(QPixmap& pixmap, const qsizetype count, const QPalette& palette)
{
	static constexpr int diameter = 22, margin = 4;
	const QRect badge{ (int)pixmap.deviceIndependentSize().width() - diameter - margin, margin, diameter, diameter };

	QPainter painter{ &pixmap };
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(Qt::NoPen);
	painter.setBrush(palette.color(QPalette::Active, QPalette::Highlight));
	painter.drawEllipse(badge);

	QFont font = painter.font();
	font.setBold(true);
	painter.setFont(font);
	painter.setPen(palette.color(QPalette::Active, QPalette::HighlightedText));
	painter.drawText(badge, Qt::AlignCenter, QString::number(count));
}

// The brief arrangement is the tiles transposed: its columns are their rows
[[nodiscard]] int transposedArrowKey(const int key)
{
	switch (key)
	{
	case Qt::Key_Left:
		return Qt::Key_Up;
	case Qt::Key_Up:
		return Qt::Key_Left;
	case Qt::Key_Right:
		return Qt::Key_Down;
	case Qt::Key_Down:
		return Qt::Key_Right;
	default:
		return key;
	}
}

} // namespace

CFileFlowView::CFileFlowView(QWidget* parent) :
	CFileListViewBase(parent),
	_tileDelegate(new CFileThumbnailDelegate{ this }),
	_briefDelegate(new CFileBriefDelegate{ this })
{
	setWrapping(true);
	setUniformItemSizes(true);
	// The items' gaps are inside the grid's cells: scrollPosition() finds an item at the viewport's top left corner
	setSpacing(0);
	setVerticalScrollMode(ScrollPerPixel);
	setHorizontalScrollMode(ScrollPerPixel);
	// As in the details view: the panel's selection model is shared by the views
	setSelectionBehavior(SelectRows);

	assert_r(connect(this, &QAbstractItemView::iconSizeChanged, this, [this] { keepPositionThrough([this] { fitItemsToWidth(); }); }));
	setArrangement(Arrangement::Tiles);
}

void CFileFlowView::setArrangement(const Arrangement arrangement)
{
	_arrangement = arrangement;
	const bool tiles = arrangement == Arrangement::Tiles;
	setItemDelegate(&fileListDelegate());
	setFlow(tiles ? LeftToRight : TopToBottom);
	// The bar along the scroll axis: with it shown only as needed, QListView lays the items out in less room, keeping the bar's room free
	setVerticalScrollBarPolicy(tiles ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
	setHorizontalScrollBarPolicy(tiles ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAlwaysOn);
	fitItemsToWidth();
}

void CFileFlowView::setLook(const FileListLook& look)
{
	_tileDelegate->setLook(look);
	_briefDelegate->setLook(look);
	CFileListViewBase::setLook(look);
	keepPositionThrough([this] { fitItemsToWidth(); });
}

std::optional<QModelIndex> CFileFlowView::cursorTarget(const int key) const
{
	const int last = model()->rowCount() - 1;
	const QModelIndex current = currentIndex();
	const int row = current.row();
	const auto itemAt = [this, last](const int targetRow) { return targetRow >= 0 && targetRow <= last ? model()->index(targetRow, 0) : QModelIndex{}; };
	const bool tiles = _arrangement == Arrangement::Tiles;
	const int lineLength = itemsPerLine();
	const int linesPerPage = tiles ? viewport()->height() / std::max(1, gridSize().height()) : viewport()->width() / std::max(1, gridSize().width());
	const int itemsPerPage = lineLength * std::max(1, linesPerPage);

	// The keys as the tiles take them
	switch (tiles ? key : transposedArrowKey(key))
	{
	case Qt::Key_Left:
		return current.isValid() ? itemAt(row - 1) : itemAt(0);
	case Qt::Key_Right:
		return current.isValid() ? itemAt(row + 1) : itemAt(0);
	case Qt::Key_Up:
		return current.isValid() ? itemAt(row - lineLength) : itemAt(0);
	case Qt::Key_Down:
		if (!current.isValid())
			return itemAt(0);
		// Onto the last item from the line before a shorter last line
		return row / lineLength < last / lineLength ? itemAt(std::min(row + lineLength, last)) : QModelIndex{};
	case Qt::Key_PageUp:
		// No further than the first line, at the cursor's place in it
		return current.isValid() ? itemAt(std::max(row - itemsPerPage, row % lineLength)) : QModelIndex{};
	case Qt::Key_PageDown:
		return current.isValid() ? itemAt(std::min(row + itemsPerPage, last)) : QModelIndex{};
	case Qt::Key_Home:
		return itemAt(0);
	case Qt::Key_End:
		return itemAt(last);
	default:
		return std::nullopt;
	}
}

CFileListDelegateBase& CFileFlowView::fileListDelegate() const
{
	if (_arrangement == Arrangement::Tiles)
		return *_tileDelegate;
	return *_briefDelegate;
}

QRect CFileFlowView::itemFillRect(const QModelIndex& index) const
{
	return _arrangement == Arrangement::Tiles ? _tileDelegate->tileFillRect(visualRect(index)) : _briefDelegate->itemFillRect(visualRect(index));
}

Qt::Orientation CFileFlowView::scrollOrientation() const
{
	return _arrangement == Arrangement::Tiles ? Qt::Vertical : Qt::Horizontal;
}

void CFileFlowView::initViewItemOption(QStyleOptionViewItem* option) const
{
	CFileListViewBase::initViewItemOption(option);
	if (_arrangement == Arrangement::Brief && !iconSize().isValid())
	{
		const int extent = style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this);
		option->decorationSize = QSize{ extent, extent };
	}
}

void CFileFlowView::execDrag(const Qt::DropActions supportedActions)
{
	QModelIndexList draggedItems = selectedIndexes();
	draggedItems.removeIf([this](const QModelIndex& index) { return !model()->flags(index).testFlag(Qt::ItemIsDragEnabled); });
	if (draggedItems.isEmpty())
		return;

	QMimeData* const mimeData = model()->mimeData(draggedItems);
	if (!mimeData)
		return;

	// The item the drag started on, which the press made current
	const QPixmap pixmap = dragPixmap(draggedItems.contains(currentIndex()) ? currentIndex() : draggedItems.front(), draggedItems.size());

	auto* drag = new QDrag{ this };
	drag->setMimeData(mimeData);
	drag->setPixmap(pixmap);
	const QSizeF pixmapSize = pixmap.deviceIndependentSize();
	drag->setHotSpot(QPointF{ pixmapSize.width() / 2, pixmapSize.height() / 2 }.toPoint());
	drag->exec(supportedActions, defaultDropAction());
}

QPixmap CFileFlowView::dragPixmap(const QModelIndex& index, const qsizetype itemCount)
{
	static constexpr int maxSize = 180;

	QStyleOptionViewItem option;
	initViewItemOption(&option);
	option.rect = QRect{ QPoint{}, gridSize() };
	option.state |= QStyle::State_Selected;

	const qreal pixelRatio = devicePixelRatioF();
	QPixmap pixmap{ gridSize() * pixelRatio };
	pixmap.setDevicePixelRatio(pixelRatio);
	pixmap.fill(Qt::transparent);
	{
		QPainter painter{ &pixmap };
		fileListDelegate().paint(&painter, option, index);
	}

	// A brief item is small: scaling it down would only shrink its name
	if (_arrangement == Arrangement::Tiles && (pixmap.width() > maxSize * pixelRatio || pixmap.height() > maxSize * pixelRatio))
	{
		pixmap = pixmap.scaled(QSize{ maxSize, maxSize } * pixelRatio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		pixmap.setDevicePixelRatio(pixelRatio);
	}

	if (itemCount > 1)
		paintItemCountBadge(pixmap, itemCount, palette());

	return pixmap;
}

void CFileFlowView::dropEvent(QDropEvent* event)
{
	QAbstractItemView::dropEvent(event);
}

void CFileFlowView::resizeEvent(QResizeEvent* event)
{
	// Rows of tiles wrap at the width, columns of brief items at the height; the items' width follows the viewport's
	const bool reflows = event->size().width() != event->oldSize().width()
		|| (_arrangement == Arrangement::Brief && event->size().height() != event->oldSize().height());
	if (!reflows)
	{
		CFileListViewBase::resizeEvent(event);
		return;
	}

	keepPositionThrough([this, event] {
		CFileListViewBase::resizeEvent(event);
		fitItemsToWidth();
	});
}

void CFileFlowView::changeEvent(QEvent* event)
{
	CFileListViewBase::changeEvent(event);
	if (event->type() == QEvent::FontChange)
		keepPositionThrough([this] { fitItemsToWidth(); });
}

void CFileFlowView::fitItemsToWidth()
{
	const bool tiles = _arrangement == Arrangement::Tiles;
	QStyleOptionViewItem option;
	initViewItemOption(&option);
	const QSize minimumItem = tiles ? _tileDelegate->minimumTileSize(std::max(iconSize().width(), 0), fontMetrics())
		: _briefDelegate->minimumItemSize(option.decorationSize, fontMetrics());
	// The items end before the viewport's right edge: QListView starts a new row before a tile that would reach it
	const int width = viewport()->width() - 1;
	// No icon size yet and a look without margins make a tile 0 px wide
	const int itemsAcross = std::max(1, width / std::max(1, minimumItem.width()));
	const QSize cell{ std::max(1, width / itemsAcross), minimumItem.height() };
	setGridSize(cell);
	// A line of items per wheel notch, at the default 3 lines per notch
	if (tiles)
		verticalScrollBar()->setSingleStep(std::max(1, cell.height() / 3));
	else
		horizontalScrollBar()->setSingleStep(std::max(1, cell.width() / 3));
}

int CFileFlowView::itemsPerLine() const
{
	const int itemCount = model()->rowCount();
	const auto lineOf = [this](const int row) {
		const QRect item = visualRect(model()->index(row, 0));
		return _arrangement == Arrangement::Tiles ? item.top() : item.left();
	};
	int items = 1;
	while (items < itemCount && lineOf(items) == lineOf(0))
		++items;
	return items;
}

void CFileFlowView::keepPositionThrough(const std::function<void()>& relayout)
{
	ScrollPosition position = scrollPosition();
	const int cursorRow = currentIndex().row();
	const auto cursor = std::find_if(position.visibleItems.begin(), position.visibleItems.end(), [cursorRow](const auto& item) { return item.first.row() == cursorRow; });
	if (cursor != position.visibleItems.end())
		std::rotate(position.visibleItems.begin(), cursor, cursor + 1);

	relayout();
	restoreScrollPosition(position);
}
