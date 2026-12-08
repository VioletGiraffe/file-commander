#include "cfilethumbnailview.h"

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

} // namespace

CFileThumbnailView::CFileThumbnailView(QWidget* parent) :
	CFileListViewBase(parent),
	_tileDelegate(new CFileThumbnailDelegate{ this })
{
	setItemDelegate(_tileDelegate);
	setFlow(LeftToRight);
	setWrapping(true);
	setUniformItemSizes(true);
	// The tiles' gaps are inside the grid's cells: scrollPosition() finds a tile at the viewport's top left corner
	setSpacing(0);
	setVerticalScrollMode(ScrollPerPixel);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	// The tiles fill the viewport's width. With the bar shown only as needed, QListView lays them out in less: it keeps the bar's width free.
	setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	// As in the details view: the panel's selection model is shared by both views
	setSelectionBehavior(SelectRows);

	assert_r(connect(this, &QAbstractItemView::iconSizeChanged, this, [this] { keepPositionThrough([this] { fitTilesToWidth(); }); }));
	fitTilesToWidth();
}

void CFileThumbnailView::setLook(const FileListLook& look)
{
	CFileListViewBase::setLook(look);
	keepPositionThrough([this] { fitTilesToWidth(); });
}

std::optional<QModelIndex> CFileThumbnailView::cursorTarget(const int key) const
{
	const int last = model()->rowCount() - 1;
	const QModelIndex current = currentIndex();
	const int row = current.row();
	const auto itemAt = [this, last](const int targetRow) { return targetRow >= 0 && targetRow <= last ? model()->index(targetRow, 0) : QModelIndex{}; };
	const int columns = columnCount();
	const int itemsPerPage = columns * std::max(1, viewport()->height() / std::max(1, gridSize().height()));

	switch (key)
	{
	case Qt::Key_Left:
		return current.isValid() ? itemAt(row - 1) : itemAt(0);
	case Qt::Key_Right:
		return current.isValid() ? itemAt(row + 1) : itemAt(0);
	case Qt::Key_Up:
		return current.isValid() ? itemAt(row - columns) : itemAt(0);
	case Qt::Key_Down:
		if (!current.isValid())
			return itemAt(0);
		// Onto the last tile from above a shorter last row
		return row / columns < last / columns ? itemAt(std::min(row + columns, last)) : QModelIndex{};
	case Qt::Key_PageUp:
		// No further than the first row, in the cursor's column
		return current.isValid() ? itemAt(std::max(row - itemsPerPage, row % columns)) : QModelIndex{};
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

CFileListDelegateBase& CFileThumbnailView::fileListDelegate() const
{
	return *_tileDelegate;
}

QRect CFileThumbnailView::itemFillRect(const QModelIndex& index) const
{
	return _tileDelegate->tileFillRect(visualRect(index));
}

void CFileThumbnailView::execDrag(const Qt::DropActions supportedActions)
{
	QModelIndexList draggedItems = selectedIndexes();
	draggedItems.removeIf([this](const QModelIndex& index) { return !model()->flags(index).testFlag(Qt::ItemIsDragEnabled); });
	if (draggedItems.isEmpty())
		return;

	QMimeData* const mimeData = model()->mimeData(draggedItems);
	if (!mimeData)
		return;

	// The tile the drag started on, which the press made current
	const QPixmap pixmap = dragPixmap(draggedItems.contains(currentIndex()) ? currentIndex() : draggedItems.front(), draggedItems.size());

	auto* drag = new QDrag{ this };
	drag->setMimeData(mimeData);
	drag->setPixmap(pixmap);
	const QSizeF pixmapSize = pixmap.deviceIndependentSize();
	drag->setHotSpot(QPointF{ pixmapSize.width() / 2, pixmapSize.height() / 2 }.toPoint());
	drag->exec(supportedActions, defaultDropAction());
}

QPixmap CFileThumbnailView::dragPixmap(const QModelIndex& index, const qsizetype itemCount)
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
		_tileDelegate->paint(&painter, option, index);
	}

	if (pixmap.width() > maxSize * pixelRatio || pixmap.height() > maxSize * pixelRatio)
	{
		pixmap = pixmap.scaled(QSize{ maxSize, maxSize } * pixelRatio, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		pixmap.setDevicePixelRatio(pixelRatio);
	}

	if (itemCount > 1)
		paintItemCountBadge(pixmap, itemCount, palette());

	return pixmap;
}

void CFileThumbnailView::dropEvent(QDropEvent* event)
{
	QAbstractItemView::dropEvent(event);
}

void CFileThumbnailView::resizeEvent(QResizeEvent* event)
{
	if (event->size().width() == event->oldSize().width())
	{
		CFileListViewBase::resizeEvent(event);
		return;
	}

	keepPositionThrough([this, event] {
		CFileListViewBase::resizeEvent(event);
		fitTilesToWidth();
	});
}

void CFileThumbnailView::changeEvent(QEvent* event)
{
	CFileListViewBase::changeEvent(event);
	if (event->type() == QEvent::FontChange)
		keepPositionThrough([this] { fitTilesToWidth(); });
}

void CFileThumbnailView::fitTilesToWidth()
{
	const QSize minimumTile = _tileDelegate->minimumTileSize(std::max(iconSize().width(), 0), fontMetrics());
	// The tiles end before the viewport's right edge: QListView starts a new row before a tile that would reach it
	const int width = viewport()->width() - 1;
	// No icon size yet and a look without margins make the tile 0 px wide
	const int columns = std::max(1, width / std::max(1, minimumTile.width()));
	setGridSize(QSize{ std::max(1, width / columns), minimumTile.height() });
	// A row of tiles per wheel notch, at the default 3 lines per notch
	verticalScrollBar()->setSingleStep(std::max(1, minimumTile.height() / 3));
}

int CFileThumbnailView::columnCount() const
{
	const int itemCount = model()->rowCount();
	const auto topOf = [this](const int row) { return visualRect(model()->index(row, 0)).top(); };
	int columns = 1;
	while (columns < itemCount && topOf(columns) == topOf(0))
		++columns;
	return columns;
}

void CFileThumbnailView::keepPositionThrough(const std::function<void()>& relayout)
{
	ScrollPosition position = scrollPosition();
	const int cursorRow = currentIndex().row();
	const auto cursor = std::find_if(position.visibleItems.begin(), position.visibleItems.end(), [cursorRow](const auto& item) { return item.first.row() == cursorRow; });
	if (cursor != position.visibleItems.end())
		std::rotate(position.visibleItems.begin(), cursor, cursor + 1);

	relayout();
	restoreScrollPosition(position);
}
