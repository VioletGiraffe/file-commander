#include "csystempreviewviewer.h"

#include "csystempreviewer.h"

#include "plugininterface/cpluginproxy.h"
#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "resize/qimage_resize.h"
#include "utils/systemthumbnail.h"


DISABLE_COMPILER_WARNINGS
#include <QDebug>
#include <QEvent>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QPointer>
#include <QSettings>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <expected>
#include <functional>
#include <utility>

// Quick view loads a file per cursor move, and a Windows preview handler loads on the GUI thread: only the file the cursor stops on is loaded
static constexpr std::chrono::milliseconds LoadDelay{ 100 };
// Resizing a window by dragging resizes the viewer on every mouse move: a larger thumbnail is requested once that stops
static constexpr std::chrono::milliseconds GrowthDelay{ 300 };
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
	_thumbnailView->setImageScaler([proxy = &proxy](QImage& dest, const QImage& source, const QRect& srcRect, Qt::TransformationMode mode) {
		ImageProcessing::resizeOrScaleWithQt(dest, source, srcRect, std::bind_front(&CPluginProxy::parallelFor, proxy), mode);
	});

	_placeholder->setAlignment(Qt::AlignCenter);
	_placeholder->setForegroundRole(QPalette::PlaceholderText);

	_loadTimer.setSingleShot(true);
	_loadTimer.setInterval(LoadDelay);
	QObject::connect(&_loadTimer, &QTimer::timeout, this, &CSystemPreviewViewer::loadPendingFile);

	_growthTimer.setSingleShot(true);
	_growthTimer.setInterval(GrowthDelay);
	QObject::connect(&_growthTimer, &QTimer::timeout, this, [this] {
		if (thumbnailOutgrown())
			requestThumbnail(_thumbnailPath, true);
	});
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

bool CSystemPreviewViewer::event(QEvent* event)
{
	if (event->type() == QEvent::DevicePixelRatioChange && thumbnailOutgrown())
		_growthTimer.start();

	return CFileViewer::event(event);
}

void CSystemPreviewViewer::resizeEvent(QResizeEvent* event)
{
	CFileViewer::resizeEvent(event);
	_previewer->setGeometry(rect());
	_thumbnailView->setGeometry(rect());
	_placeholder->setGeometry(rect());

	if (thumbnailOutgrown())
		_growthTimer.start();
}

void CSystemPreviewViewer::loadPendingFile()
{
	assert_and_return_r(!_pendingPath.isEmpty(), );

	if (!CSystemPreviewer::canPreview(_pendingPath))
	{
		requestThumbnail(std::exchange(_pendingPath, {}), false);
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

void CSystemPreviewViewer::requestThumbnail(const QString& path, const bool ofDisplayedFile)
{
	const auto request = std::make_shared<ThumbnailRequest>();
	if (!ofDisplayedFile)
		request->newFile = _thumbnailView->expectImage(false); // The zoom and pan carry over between files, as in the image viewer
	_thumbnailRequest = request;

	const int requestedSize = _thumbnailRequestedSize = wantedThumbnailSize();
	const ThumbnailSource source = QSettings{}.value(KEY_INTERFACE_STORE_THUMBNAILS, INTERFACE_STORE_THUMBNAILS_DEFAULT).toBool()
		? ThumbnailSource::CacheOrExtract : ThumbnailSource::CacheOrExtractWithoutStoring;
	_proxy.enqueue([this, proxy = &_proxy, path, requestedSize, source, weakRequest = std::weak_ptr{ request }] {
		// Superseded while queued: the extraction would only hold the file and a pool thread
		if (weakRequest.expired())
			return;

		std::expected<QImage, QString> thumbnail = systemThumbnail(path, requestedSize, source);
		if (!thumbnail)
			qInfo() << "No system thumbnail for" << path << "-" << thumbnail.error();

		proxy->execOnUiThread([this, path, requestedSize, weakRequest, thumbnail = std::move(thumbnail).value_or(QImage{})] {
			// The viewer holds the only lasting reference: a live request means this viewer is alive and still wants it
			const auto pendingRequest = weakRequest.lock();
			if (!pendingRequest)
				return;

			_thumbnailRequest.reset();
			// Measured on cover art and small DNG previews: a request larger than the source returns the source's own size
			_noLargerThumbnail = std::max(thumbnail.width(), thumbnail.height()) < requestedSize;
			if (!pendingRequest->newFile)
			{
				const QSize displayedSize = _thumbnailView->sourceImage().size();
				if (std::max(thumbnail.width(), thumbnail.height()) > std::max(displayedSize.width(), displayedSize.height()))
					_thumbnailView->replaceImageResolution(thumbnail);
				return;
			}

			if (thumbnail.isNull())
			{
				showPlaceholder(tr("The system has no thumbnail for this file"));
				return;
			}

			pendingRequest->newFile->showFinal({ thumbnail, QFileInfo(path).suffix(), {} });
			_thumbnailPath = path;
			_thumbnailView->show();
			_placeholder->hide();
			if (thumbnailOutgrown()) // The viewer grew during the extraction
				_growthTimer.start();
		});
	});
}

int CSystemPreviewViewer::wantedThumbnailSize() const
{
	// At most MaxCachedThumbnailSize: the Windows thumbnail cache stores no larger size, so a larger request is extracted again on every view (measured)
	return std::min(static_cast<int>(std::max({ width(), height(), MinThumbnailSize }) * devicePixelRatioF()), MaxCachedThumbnailSize);
}

bool CSystemPreviewViewer::thumbnailOutgrown() const
{
	if (_thumbnailPath.isEmpty() || _noLargerThumbnail)
		return false;

	const QSize displayedSize = _thumbnailView->sourceImage().size();
	return wantedThumbnailSize() > std::max({ displayedSize.width(), displayedSize.height(), _thumbnailRequestedSize });
}

void CSystemPreviewViewer::unloadPreview()
{
	_loadTimer.stop();
	_growthTimer.stop();
	_pendingPath.clear();
	_thumbnailPath.clear();
	_noLargerThumbnail = false;
	_thumbnailRequest.reset();
	_thumbnailView->hide();
	_previewer->unload();
}

void CSystemPreviewViewer::showPlaceholder(const QString& text)
{
	_placeholder->setText(text);
	_placeholder->show();
}
