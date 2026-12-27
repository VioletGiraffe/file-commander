#include "ceditorwindow.h"

#include "settings.h"


// Submodule includes
#include "textfileeditor.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/cpersistenceenabler.h"
#include "widgets/widgetutils.h"


DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QCloseEvent>
#include <QFileInfo>
#include <QKeySequence>
#include <QList>
#include <QMenu>
#include <QMenuBar>
RESTORE_COMPILER_WARNINGS

CEditorWindow::CEditorWindow() :
	_editor(new TextFileEditor{ KEY_EDITOR_SETTINGS_ROOT })
{
	setAttribute(Qt::WA_DeleteOnClose);
	setCentralWidget(_editor);
	setWindowIcon(_editor->windowIcon());
	_editor->setEditorFont(CLightningFastViewerWidget::preferredFixedFont(font()));

	QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
	fileMenu->addActions(_editor->fileActions());
	fileMenu->addSeparator();
	QAction* closeAction = fileMenu->addAction(tr("&Close"), this, &QWidget::close);
	QList<QKeySequence> closeKeys = QKeySequence::keyBindings(QKeySequence::Close);
#ifndef __APPLE__
	closeKeys.push_back(QKeySequence{ Qt::CTRL | Qt::Key_Q }); // On Linux, only the main window's Ctrl+Q quits; macOS keeps Cmd+Q for the system's Quit
#endif
	closeAction->setShortcuts(closeKeys);

	menuBar()->addMenu(tr("&Edit"))->addActions(_editor->editActions());
	menuBar()->addMenu(tr("&View"))->addActions(_editor->viewActions());

	connect(_editor, &TextFileEditor::modificationChanged, this, &QWidget::setWindowModified);
	_editor->setFocus();

	enablePersistence(this, QStringLiteral("UI/EditorWindow"), CPersistenceEnabler::Delayed{ false }, CPersistenceEnabler::SetDefaultSize{ true },
		CPersistenceEnabler::PersistViewHeaders{ true }, CPersistenceEnabler::Cascade{ true });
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
