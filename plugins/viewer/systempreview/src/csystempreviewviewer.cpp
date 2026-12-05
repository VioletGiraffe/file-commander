#include "csystempreviewviewer.h"

#include "csystempreviewer.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QLabel>
#include <QPointer>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <utility>

// Quick view loads a file per cursor move, and a Windows preview handler loads on the GUI thread: only the file the cursor stops on is loaded
static constexpr std::chrono::milliseconds LoadDelay{ 100 };

CSystemPreviewViewer::CSystemPreviewViewer() :
	_previewer{ new CSystemPreviewer(this) },
	_placeholder{ new QLabel(this) }
{
	// Click and Tab focus reach a widget with a focus proxy only if the proxy's own policy accepts them
	_previewer->setFocusPolicy(Qt::StrongFocus);
	setFocusProxy(_previewer);

	_placeholder->setAlignment(Qt::AlignCenter);
	_placeholder->setForegroundRole(QPalette::PlaceholderText);

	_loadTimer.setSingleShot(true);
	_loadTimer.setInterval(LoadDelay);
	QObject::connect(&_loadTimer, &QTimer::timeout, this, &CSystemPreviewViewer::loadPendingFile);
}

void CSystemPreviewViewer::closeFile()
{
	unloadPreview();
	showPlaceholder(tr("The file was closed"));
}

QString CSystemPreviewViewer::tryLoadFile(const QString& path)
{
	unloadPreview();
	showPlaceholder({});

	if (!CSystemPreviewer::canPreview(path))
		return tr("The system has no previewer for this file type");

	_pendingPath = path;
	_loadTimer.start();
	return {};
}

void CSystemPreviewViewer::resizeEvent(QResizeEvent* event)
{
	CFileViewer::resizeEvent(event);
	_previewer->setGeometry(rect());
	_placeholder->setGeometry(rect());
}

void CSystemPreviewViewer::loadPendingFile()
{
	assert_and_return_r(!_pendingPath.isEmpty(), );

	const QPointer guard(this);
	const QString error = _previewer->load(std::exchange(_pendingPath, {}));
	if (!guard) // Deleted during the load: see CSystemPreviewer::load()
		return;

	if (!error.isEmpty())
		showLoadError(error);
	else if (_previewer->isLoaded()) // Not when the load was cancelled
		_placeholder->hide();
}

void CSystemPreviewViewer::unloadPreview()
{
	_loadTimer.stop();
	_pendingPath.clear();
	_previewer->unload();
}

void CSystemPreviewViewer::showPlaceholder(const QString& text)
{
	_placeholder->setText(text);
	_placeholder->show();
}
