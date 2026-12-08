#include "cfilebriefdelegate.h"

#include "panel/filelistwidget/cfileflowview.h"
#include "panel/filelistwidget/model/cfilelistmodel.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QFontMetrics>
#include <QListView>
#include <QPainter>
#include <QPalette>
#include <QStyle>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

// The narrowest item shows about this many characters of the name
static constexpr int minimumNameLength = 20;

QSize CFileBriefDelegate::minimumItemSize(const QSize& iconSize, const QFontMetrics& fontMetrics) const
{
	return {
		2 * (_look.rowFillInset + _look.contentHMargin) + iconSize.width() + minimumNameLength * fontMetrics.averageCharWidth(),
		std::max(iconSize.height(), fontMetrics.height()) + 2 * _look.contentVMargin + _look.rowFillGap
	};
}

QRect CFileBriefDelegate::itemFillRect(const QRect& item) const
{
	// As a details row's: the items at the view's left edge line up with its rows
	return item.adjusted(_look.rowFillInset, 0, -_look.rowFillInset, -_look.rowFillGap);
}

QRect CFileBriefDelegate::contentRect(const QRect& item) const
{
	return itemFillRect(item).adjusted(_look.contentHMargin, _look.contentVMargin, -_look.contentHMargin, -_look.contentVMargin);
}

void CFileBriefDelegate::updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	QStyleOptionViewItem opt = option;
	opt.rect = contentRect(option.rect);
	QStyledItemDelegate::updateEditorGeometry(editor, opt, index);
}

void CFileBriefDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	const auto* view = qobject_cast<const CFileFlowView*>(option.widget);
	assert_and_return_r(view, );

	QStyleOptionViewItem opt = option;
	opt.palette.setColor(QPalette::Text, paintHighlight(*painter, option, index, itemFillRect(option.rect), view->shownAsActivePanel()));
	// Shown by the highlight
	opt.state &= ~(QStyle::State_MouseOver | QStyle::State_Selected | QStyle::State_HasFocus);
	opt.rect = contentRect(option.rect);
	QStyledItemDelegate::paint(painter, opt, index);
}

void CFileBriefDelegate::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const
{
	CFileListDelegateBase::initStyleOption(option, index);
	option->text = index.data(FullDisplayNameRole).toString();
}

QSize CFileBriefDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& /*index*/) const
{
	const auto* view = qobject_cast<const QListView*>(option.widget);
	assert_and_return_r(view, {});
	return view->gridSize();
}
