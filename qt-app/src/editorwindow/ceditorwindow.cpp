#include "ceditorwindow.h"

#include "settings.h"


// Submodule includes
#include "textfileeditor.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/cpersistenceenabler.h"
#include "widgets/widgetutils.h"


DISABLE_COMPILER_WARNINGS
#include <QCloseEvent>
#include <QFileInfo>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
RESTORE_COMPILER_WARNINGS

CEditorWindow::CEditorWindow() :
	_editor(new TextFileEditor{ KEY_EDITOR_FIND_ROOT })
{
	setAttribute(Qt::WA_DeleteOnClose);
	setCentralWidget(_editor);
	_editor->setEditorFont(CLightningFastViewerWidget::preferredFixedFont(font()));

	QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
	fileMenu->addActions(_editor->fileActions());
	fileMenu->addSeparator();
	fileMenu->addAction(tr("&Close"), QKeySequence::Close, this, &QWidget::close);

	menuBar()->addMenu(tr("&Edit"))->addActions(_editor->editActions());
	menuBar()->addMenu(tr("&View"))->addAction(_editor->lineWrapAction());

	connect(_editor, &TextFileEditor::modificationChanged, this, &QWidget::setWindowModified);
	_editor->setFocus();

	enablePersistence(this, QStringLiteral("UI/EditorWindow"), CPersistenceEnabler::Delayed{ false });
}

bool CEditorWindow::open(const QString& path, QWidget* dialogParent)
{
	if (!_editor->open(path, dialogParent))
		return false;

	const QFileInfo fi{ path };
	setWindowTitle(fi.fileName() + "[*] [" + fi.absolutePath() + "]");
	setWindowFilePath(path); // macOS only: the title bar's document proxy icon
	return true;
}

const QString& CEditorWindow::filePath() const
{
	return _editor->filePath();
}

void CEditorWindow::closeEvent(QCloseEvent* event)
{
	if (!_closeAccepted && _editor->isModified())
	{
		WidgetUtils::bringWindowToFront(this); // Shows the text the prompt asks about, also on exit
		if (!_editor->resolveUnsavedChanges())
		{
			event->ignore();
			return;
		}
	}

	_closeAccepted = true;
	QMainWindow::closeEvent(event);
}
