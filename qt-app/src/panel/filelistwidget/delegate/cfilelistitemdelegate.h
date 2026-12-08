#pragma once

#include "cfilelistdelegatebase.h"

// Paints the cells only. The view paints the selection and the cursor behind the row, in the fill rect defined here.
class CFileListItemDelegate final : public CFileListDelegateBase
{
public:
	using CFileListDelegateBase::CFileListDelegateBase;

	// The part of a row that a selection or cursor fill covers
	[[nodiscard]] QRect rowFillRect(const QRect& row) const;
	// The x of the look's margin line. nameCell: the view's item options, with the rect of a Name cell.
	[[nodiscard]] int marginLineX(const QStyleOptionViewItem& nameCell) const;

	void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

protected:
	void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;
};
