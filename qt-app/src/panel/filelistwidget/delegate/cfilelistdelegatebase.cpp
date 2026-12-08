#include "cfilelistdelegatebase.h"

#include "panel/filelistwidget/model/cfilelistmodel.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "theme/ctintedsvgiconengine.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QVariant>
RESTORE_COMPILER_WARNINGS

void CFileListDelegateBase::setLook(const FileListLook& look)
{
	_look = look;
}

const FileListLook& CFileListDelegateBase::look() const
{
	return _look;
}

// Item rename handling
QWidget* CFileListDelegateBase::createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	QWidget* editor = QStyledItemDelegate::createEditor(parent, option, index);
	QStyledItemDelegate::setEditorData(editor, index);
	auto* lineEditor = dynamic_cast<QLineEdit*>(editor);
	assert_and_return_r(lineEditor && index.isValid(), editor);

	auto* model = dynamic_cast<const CFileListModel*>(index.model());
	assert_and_return_message_r(model, "Something has changed in the model hierarchy", editor);

	if (model->rowAt(index).type() == File)
	{
		const QString itemName = lineEditor->text();
		const auto dot = static_cast<int>(itemName.lastIndexOf('.'));
		if (dot != -1)
		{
			QMetaObject::invokeMethod(lineEditor, [=]() {
				lineEditor->setSelection(0, dot);
			}, Qt::QueuedConnection);
		}
	}

	return editor;
}

void CFileListDelegateBase::setEditorData(QWidget* /*editor*/, const QModelIndex& /*index*/) const
{
}

void CFileListDelegateBase::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const
{
	QStyledItemDelegate::initStyleOption(option, index);

	if (const QVariant glyph = index.data(FileGlyphRole); glyph.isValid())
		option->icon = glyphIcon(static_cast<FileGlyph>(glyph.toInt()), option->palette.color(QPalette::Text));
}

QColor CFileListDelegateBase::paintHighlight(QPainter& painter, const QStyleOptionViewItem& option, const QModelIndex& index, const QRect& fill, const bool activePanel) const
{
	const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
	assert_and_return_r(view, option.palette.color(QPalette::Text));

	const bool selected = option.state.testFlag(QStyle::State_Selected);
	// A drag image is painted off screen, without the cursor
	const bool cursor = painter.device() == view->viewport() && index.row() == view->currentIndex().row();
	const FileListItemHighlight highlight = itemHighlight(_look, option.palette, selected, cursor, activePanel);
	paintItemHighlight(painter, highlight, fill, _look.rowFillRadius);
	return highlight.text.isValid() ? highlight.text : option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
}

QIcon CFileListDelegateBase::glyphIcon(const FileGlyph glyph, const QColor& color) const
{
	static constexpr qsizetype maxCachedIcons = 16;
	if (_glyphIconByColor.size() >= maxCachedIcons)
		_glyphIconByColor.clear(); // the colours of earlier themes

	const std::pair key{ static_cast<int>(glyph), color.rgba() };
	auto it = _glyphIconByColor.constFind(key);
	if (it == _glyphIconByColor.constEnd())
		it = _glyphIconByColor.insert(key, tintedSvgIcon(fileGlyphResource(glyph), [color] { return color; }));
	return *it;
}

bool CFileListDelegateBase::eventFilter(QObject * object, QEvent * event)
{
	QWidget *editor = qobject_cast<QWidget*>(object);
	if (!editor)
		return QStyledItemDelegate::eventFilter(object, event);

	if (event->type() == QEvent::KeyPress)
	{
		switch (static_cast<QKeyEvent *>(event)->key())
		{
		case Qt::Key_Tab:
			emit closeEditor(editor, EditNextItem);
			return true;
		case Qt::Key_Backtab:
			emit closeEditor(editor, EditPreviousItem);
			return true;
		case Qt::Key_Enter: // Numpad Enter
		case Qt::Key_Return:
			// don't filter enter key events for QTextEdit
			if (!qobject_cast<QTextEdit *>(editor) && !qobject_cast<QPlainTextEdit*>(editor))
			{
				// commit data
				emit commitData(editor);
				emit closeEditor(editor);
				return true;
			}

			return QStyledItemDelegate::eventFilter(object, event);
		case Qt::Key_Escape:
			// don't commit data
			emit closeEditor(editor, QAbstractItemDelegate::RevertModelCache);
			return true;
		case Qt::Key_Up:
		case Qt::Key_Down:
			// don't commit data
			emit closeEditor(editor, QAbstractItemDelegate::RevertModelCache);
			// Don't consume the event so that the TreeView will handle this event and highlight the next item properly
			return QStyledItemDelegate::eventFilter(object, event);
		default:
			return QStyledItemDelegate::eventFilter(object, event);
		}
	}
	else if (event->type() == QEvent::FocusOut || (event->type() == QEvent::Hide && editor->isWindow()))
	{
		//the Hide event will take care of he editors that are in fact complete dialogs
		if (!editor->isActiveWindow() || (QApplication::focusWidget() != editor))
		{
			QWidget *w = QApplication::focusWidget();
			while (w)
			{ // don't worry about focus changes internally in the editor
				if (w == editor)
					return QStyledItemDelegate::eventFilter(object, event);

				w = w->parentWidget();
			}

			emit closeEditor(editor, NoHint);
		}
	}
	else if (event->type() == QEvent::ShortcutOverride)
	{
		if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape)
		{
			event->accept();
			return true;
		}
	}

	return QStyledItemDelegate::eventFilter(object, event);
}
