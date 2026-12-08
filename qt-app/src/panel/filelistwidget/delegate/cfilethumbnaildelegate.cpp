#include "cfilethumbnaildelegate.h"

#include "panel/filelistwidget/cfilethumbnailview.h"
#include "panel/filelistwidget/model/cfilelistmodel.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QFontMetrics>
#include <QPainter>
#include <QStringList>
#include <QTextLayout>
#include <QTextOption>
RESTORE_COMPILER_WARNINGS

#include <utility>

namespace {

constexpr int nameLines = 2;

// Centred in up to nameLines lines of area: wrapped at word boundaries where possible, the last line elided in the middle so the extension shows
void paintName(QPainter& painter, const QString& name, const QRect& area, const QFont& font, const QColor& color)
{
	const QFontMetrics metrics{ font };
	QTextLayout layout{ name, font };
	QTextOption textOption;
	textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	layout.setTextOption(textOption);

	QStringList lines;
	layout.beginLayout();
	for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine())
	{
		line.setLineWidth(area.width());
		if (lines.size() == nameLines - 1)
		{
			lines.push_back(metrics.elidedText(name.mid(line.textStart()), Qt::ElideMiddle, area.width()));
			break;
		}

		QString text = name.mid(line.textStart(), line.textLength());
		while (text.endsWith(QChar::Space)) // Left at the end of a line wrapped at a word boundary: it would shift the centred text
			text.chop(1);
		lines.push_back(std::move(text));
	}
	layout.endLayout();

	painter.save();
	painter.setFont(font);
	painter.setPen(color);
	for (int i = 0; i < (int)lines.size(); ++i)
		painter.drawText(QRect{ area.left(), area.top() + i * metrics.height(), area.width(), metrics.height() }, Qt::AlignHCenter | Qt::AlignTop, lines[i]);
	painter.restore();
}

} // namespace

QSize CFileThumbnailDelegate::minimumTileSize(const int thumbnailSize, const QFontMetrics& fontMetrics) const
{
	return {
		_look.tileGap + 2 * _look.contentHMargin + thumbnailSize,
		_look.tileGap + 3 * _look.contentVMargin + thumbnailSize + nameLines * fontMetrics.height()
	};
}

QRect CFileThumbnailDelegate::tileFillRect(const QRect& tile) const
{
	const int before = _look.tileGap / 2, after = _look.tileGap - before;
	return tile.adjusted(before, before, -after, -after);
}

CFileThumbnailDelegate::TileLayout CFileThumbnailDelegate::tileLayout(const QRect& tile, const int thumbnailSize, const int lineHeight) const
{
	TileLayout layout;
	layout.fill = tileFillRect(tile);
	const QRect content = layout.fill.adjusted(_look.contentHMargin, _look.contentVMargin, -_look.contentHMargin, -_look.contentVMargin);
	layout.image = QRect{ content.left() + (content.width() - thumbnailSize) / 2, content.top(), thumbnailSize, thumbnailSize };
	layout.name = QRect{ content.left(), layout.image.bottom() + 1 + _look.contentVMargin, content.width(), nameLines * lineHeight };
	return layout;
}

void CFileThumbnailDelegate::updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const
{
	const auto* view = qobject_cast<const CFileThumbnailView*>(option.widget);
	assert_and_return_r(view, );

	// Over the name's first line, as wide as the fill
	const TileLayout tile = tileLayout(option.rect, view->iconSize().width(), option.fontMetrics.height());
	const int height = editor->sizeHint().height();
	editor->setGeometry(QRect{ tile.fill.left(), tile.name.top() + (option.fontMetrics.height() - height) / 2, tile.fill.width(), height });
}

void CFileThumbnailDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	const auto* view = qobject_cast<const CFileThumbnailView*>(option.widget);
	assert_and_return_r(view, );

	const TileLayout tile = tileLayout(option.rect, view->iconSize().width(), option.fontMetrics.height());
	const bool selected = option.state.testFlag(QStyle::State_Selected);
	// A drag image is painted off screen, without the cursor
	const bool cursor = painter->device() == view->viewport() && index.row() == view->currentIndex().row();
	const FileListItemHighlight highlight = itemHighlight(_look, option.palette, selected, cursor, view->shownAsActivePanel());
	paintItemHighlight(*painter, highlight, tile.fill, _look.rowFillRadius);

	const QColor textColor = highlight.text.isValid() ? highlight.text : option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
	QStyleOptionViewItem opt = option;
	opt.palette.setColor(QPalette::Text, textColor); // The colour of a glyph icon
	initStyleOption(&opt, index);
	opt.icon.paint(painter, tile.image, Qt::AlignCenter, opt.state.testFlag(QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled);

	paintName(*painter, index.data(FullNameRole).toString(), tile.name, opt.font, textColor);
}

QSize CFileThumbnailDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const
{
	const auto* view = qobject_cast<const QListView*>(option.widget);
	assert_and_return_r(view, {});
	return view->gridSize();
}
