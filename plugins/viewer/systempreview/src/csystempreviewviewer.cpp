#include "csystempreviewviewer.h"

#include "csystempreviewer.h"

#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "resize/qimage_resize.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
#include <QLabel>
#include <QPointer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <functional>
#include <utility>

// Quick view loads a file per cursor move, and a Windows preview handler loads on the GUI thread: only the file the cursor stops on is loaded
static constexpr std::chrono::milliseconds LoadDelay{ 100 };
// For a viewer not laid out yet
static constexpr int MinThumbnailSize = 256;
static constexpr int MaxCachedThumbnailSize = 2560;

CSystemPreviewViewer::CSystemPreviewViewer(CPluginProxy& proxy) :
	_proxy{ proxy },
	_previewer{ new CSystemPreviewer(this) },
	_thumbnailView{ new CImageViewerWidget(this) },
	_placeholder{ new QLabel(this) }
{
	// Click and Tab focus reach a widget with a focus proxy only if the proxy's own policy accepts them
	_previewer->setFocusPolicy(Qt::StrongFocus);
	setFocusProxy(_previewer);

	_thumbnailView->hide();
	_thumbnailView->setInfoStripCaption(tr("System thumbnail"));
	// The proxy outlives every viewer, so the captured pointer stays valid in copies of the scaler that outlive this one.
	ImageProcessing::ParallelForFn parallelFor = [proxy = &proxy](size_t count, const std::function<void(size_t)>& body) {
		proxy->parallelFor(count, body);
	};
	_thumbnailView->setImageScaler([parallelFor = std::move(parallelFor)](QImage& dest, const QImage& source, const QRect& srcRect, Qt::TransformationMode mode) {
		const auto kernel = mode == Qt::FastTransformation ? ImageProcessing::ResizeKernel::NearestNeighbor : ImageProcessing::ResizeKernel::Auto;
		if (!ImageProcessing::resize(dest, source, srcRect, parallelFor, kernel))
			CImageViewerWidget::scaleWithQt(dest, source, srcRect, mode);
	});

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

	if (!CSystemPreviewer::canPreview(path) && !CSystemPreviewer::hasThumbnailProvider(path))
		return tr("The system has no previewer or thumbnail for this file type");

	_pendingPath = path;
	_loadTimer.start();
	return {};
}

void CSystemPreviewViewer::resizeEvent(QResizeEvent* event)
{
	CFileViewer::resizeEvent(event);
	_previewer->setGeometry(rect());
	_thumbnailView->setGeometry(rect());
	_placeholder->setGeometry(rect());
}

void CSystemPreviewViewer::loadPendingFile()
{
	assert_and_return_r(!_pendingPath.isEmpty(), );

	if (!CSystemPreviewer::canPreview(_pendingPath))
	{
		requestThumbnail(std::exchange(_pendingPath, {}));
		return;
	}

	const QPointer guard(this);
	const QString error = _previewer->load(std::exchange(_pendingPath, {}));
	if (!guard) // Deleted during the load: see CSystemPreviewer::load()
		return;

	if (!error.isEmpty())
		showLoadError(error);
	else if (_previewer->isLoaded()) // Not when the load was cancelled
		_placeholder->hide();
}

void CSystemPreviewViewer::requestThumbnail(const QString& path)
{
	const auto request = std::make_shared<CImageViewerWidget::PendingImage>(_thumbnailView->expectImage());
	_thumbnailRequest = request;

	// Sized for the viewer as it is now: a thumbnail is not requested again when the viewer grows.
	// At most MaxCachedThumbnailSize: the system thumbnail cache stores no larger size, so a larger request is extracted again on every view (measured).
	const int requestedSize = std::min(static_cast<int>(std::max({ width(), height(), MinThumbnailSize }) * devicePixelRatioF()), MaxCachedThumbnailSize);
	_proxy.enqueue([this, proxy = &_proxy, path, requestedSize, weakRequest = std::weak_ptr{ request }] {
		// Superseded while queued: the extraction would only hold the file and a pool thread
		if (weakRequest.expired())
			return;

		QImage thumbnail = CSystemPreviewer::thumbnail(path, requestedSize);
		proxy->execOnUiThread([this, path, weakRequest, thumbnail = std::move(thumbnail)] {
			// The viewer holds the only lasting reference: a live request means this viewer is alive and still wants it
			const auto pendingRequest = weakRequest.lock();
			if (!pendingRequest)
				return;

			_thumbnailRequest.reset();
			if (thumbnail.isNull())
			{
				showPlaceholder(tr("The system has no thumbnail for this file"));
				return;
			}

			pendingRequest->showFinal({ thumbnail, QFileInfo(path).suffix(), {} });
			_thumbnailView->show();
			_placeholder->hide();
		});
	});
}

void CSystemPreviewViewer::unloadPreview()
{
	_loadTimer.stop();
	_pendingPath.clear();
	_thumbnailRequest.reset();
	_thumbnailView->hide();
	_previewer->unload();
}

void CSystemPreviewViewer::showPlaceholder(const QString& text)
{
	_placeholder->setText(text);
	_placeholder->show();
}
