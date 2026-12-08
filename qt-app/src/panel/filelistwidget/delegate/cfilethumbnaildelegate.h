#pragma once

#include "cfilelistdelegatebase.h"

class QFontMetrics;

// Paints a tile of the thumbnail view: the selection and cursor fill, the thumbnail or the icon in a square, the name below it
class CFileThumbnailDelegate final : public CFileListDelegateBase
{
public:
	using CFileListDelegateBase::CFileListDelegateBase;

	// The smallest tile for thumbnails of thumbnailSize px and names in the font of fontMetrics
	[[nodiscard]] QSize minimumTileSize(int thumbnailSize, const QFontMetrics& fontMetrics) const;
	// The part of the tile that a selection or cursor fill covers
	[[nodiscard]] QRect tileFillRect(const QRect& tile) const;

	void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	// The view's grid size: every tile fills its cell
	QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
	struct TileLayout
	{
		QRect fill, image, name;
	};
	[[nodiscard]] TileLayout tileLayout(const QRect& tile, int thumbnailSize, int lineHeight) const;
};
