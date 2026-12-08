#pragma once

#include "cfilelistdelegatebase.h"

class QFontMetrics;

// Paints an item of the brief view: the selection and cursor fill, the icon and the name on one line
class CFileBriefDelegate final : public CFileListDelegateBase
{
public:
	using CFileListDelegateBase::CFileListDelegateBase;

	// The narrowest item for icons of iconSize and names in the font of fontMetrics
	[[nodiscard]] QSize minimumItemSize(const QSize& iconSize, const QFontMetrics& fontMetrics) const;
	// The part of the item that a selection or cursor fill covers
	[[nodiscard]] QRect itemFillRect(const QRect& item) const;

	void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	// The view's grid size: every item fills its cell
	QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

protected:
	// The text is FullDisplayNameRole: the Name column's has no extension
	void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;

private:
	// The part of the fill that holds the icon and the name
	[[nodiscard]] QRect contentRect(const QRect& item) const;
};
