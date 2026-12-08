#pragma once

#include "iconprovider/fileglyph.h"
#include "panel/filelistwidget/filelistlook.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QHash>
#include <QIcon>
#include <QStyledItemDelegate>
RESTORE_COMPILER_WARNINGS

#include <utility>

class QPainter;

// What every view of a panel's file list paints its items with: the look, the glyph icons, the rename editor
class CFileListDelegateBase : public QStyledItemDelegate
{
public:
	using QStyledItemDelegate::QStyledItemDelegate;

	// Changes the items' geometry: the view must lay its items out again
	void setLook(const FileListLook& look);
	[[nodiscard]] const FileListLook& look() const;

	QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	// Does nothing: the view calls it on every dataChanged over the edited cell, and refilling would discard the text typed so far
	// createEditor() fills the editor instead: a row's name never changes
	void setEditorData(QWidget * editor, const QModelIndex & index) const override;

protected:
	// A glyph takes the item's text colour, which paint() and the view set for highlighted items
	void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override;
	bool eventFilter(QObject *object, QEvent *event) override;

	// For a view whose delegate paints the selection and the cursor: paints the item's highlight over fill. Returns the item's text colour on it.
	// activePanel: see IFileListView::setShownAsActivePanel()
	[[nodiscard]] QColor paintHighlight(QPainter& painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& fill, bool activePanel) const;

protected:
	FileListLook _look;

private:
	[[nodiscard]] QIcon glyphIcon(FileGlyph glyph, const QColor& color) const;

private:
	// A few entries per theme: the text colours of plain, selected and cursor items
	mutable QHash<std::pair<int, QRgb>, QIcon> _glyphIconByColor;
};
