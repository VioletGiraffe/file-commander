#include "ccontactsheet.h"

#include "plugininterface/cpluginproxy.h"
#include "settings.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "threading/thread_helpers.h"
#include "utils/painterutils.h"
#include "utils/systemthumbnail.h"


DISABLE_COMPILER_WARNINGS
#include <QDir>
#include <QEvent>
#include <QHelpEvent>
#include <QImage>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QSettings>
#include <QtMath>
#include <QToolTip>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <string>
#include <utility>

static constexpr size_t MaxTiles = 24;
// Quick view shows a folder per cursor move: only the folder the cursor stops on gets its sheet
static constexpr std::chrono::milliseconds StartDelay{ 150 };

static constexpr int MinTileSize = 150;
static constexpr int TileSpacing = 6;
// Tiles are seldom wider than this, and the systems' thumbnail caches store this size
static constexpr int ThumbnailSize = 256;

[[nodiscard]] static uint32_t maxThumbnailsAtOnce()
{
	return std::clamp(CpuCount::get().physicalCoreCount(), 2u, 4u);
}

[[nodiscard]] static ThumbnailSource thumbnailSource()
{
	return QSettings{}.value(KEY_INTERFACE_STORE_THUMBNAILS, INTERFACE_STORE_THUMBNAILS_DEFAULT).toBool()
		? ThumbnailSource::CacheOrExtract : ThumbnailSource::CacheOrExtractWithoutStoring;
}

CContactSheet::CContactSheet(CPluginProxy& proxy, QWidget* parent) :
	QWidget(parent),
	_proxy{ proxy }
{
	QSizePolicy policy{ QSizePolicy::Preferred, QSizePolicy::Preferred };
	policy.setHeightForWidth(true);
	setSizePolicy(policy);

	_startTimer.setSingleShot(true);
	_startTimer.setInterval(StartDelay);
	connect(&_startTimer, &QTimer::timeout, this, &CContactSheet::startWork);
}

CContactSheet::~CContactSheet()
{
	stop();
}

void CContactSheet::setSource(ContactSheetSource source)
{
	if (_cancelled && source == _source && std::ranges::none_of(_tiles, &Tile::failed))
		return;

	stop();
	_source = std::move(source);
	_cancelled = std::make_shared<std::atomic_bool>(false);
	_fileChoice = FileChoice::NotMade;
	_tiles.clear();
	_nextTileToRequest = 0;
	updateGeometry();
	update();

	if (_active)
		_startTimer.start();
}

void CContactSheet::setActive(const bool active)
{
	_active = active;
	if (!active)
	{
		_startTimer.stop();
		if (_fileChoice == FileChoice::Running)
		{
			*_cancelled = true;
			_cancelled = std::make_shared<std::atomic_bool>(false);
			_fileChoice = FileChoice::NotMade;
		}
	}
	else if (_cancelled)
		startWork();
}

void CContactSheet::stop()
{
	_startTimer.stop();
	if (_cancelled)
		*_cancelled = true;
	_cancelled.reset();
	_nextTileToRequest = _tiles.size();
	if (_fileChoice == FileChoice::Running)
		_fileChoice = FileChoice::NotMade;
}

void CContactSheet::startWork()
{
	if (_fileChoice == FileChoice::NotMade)
		chooseFiles();
	else
		startThumbnails();
}

void CContactSheet::chooseFiles()
{
	_fileChoice = FileChoice::Running;
	_proxy.enqueue([this, proxy = &_proxy, source = _source, cancelled = _cancelled]() mutable {
		if (*cancelled)
			return;

		auto files = chooseContactSheetFiles(std::move(source), MaxTiles, [&cancelled] { return cancelled->load(); });
		proxy->execOnUiThread([this, cancelled, files = std::move(files)] {
			// Not cancelled: the sheet is alive and still shows this source
			if (!*cancelled)
				showChosenFiles(files);
		});
	});
}

void CContactSheet::showChosenFiles(std::vector<DatedPath> files)
{
	_fileChoice = FileChoice::Made;
	for (DatedPath& file : files)
		_tiles.push_back({ .file = std::move(file) });
	updateGeometry();
	update();
	startThumbnails();
}

void CContactSheet::startThumbnails()
{
	static const uint32_t maxAtOnce = maxThumbnailsAtOnce();
	const int pixelSize = qCeil(ThumbnailSize * devicePixelRatioF());
	const ThumbnailSource source = thumbnailSource();
	while (_active && _nextTileToRequest < _tiles.size() && _thumbnailsBeingMade < maxAtOnce)
	{
		const size_t tileIndex = _nextTileToRequest++;
		++_thumbnailsBeingMade;

		// self is dereferenced only on the UI thread
		_proxy.enqueue([self = QPointer{ this }, proxy = &_proxy, tileIndex, path = _tiles[tileIndex].file.path, pixelSize, source, cancelled = _cancelled] {
			QImage image;
			// Contained, so that the request is always counted as done: allocating an image can throw
			try
			{
				if (!*cancelled)
					image = systemThumbnail(path, pixelSize, source, cancelled.get()).value_or(QImage{});
			}
			catch (const std::exception& e)
			{
				assert_unconditional_r(std::string{ "Exception making a thumbnail: " } + e.what());
			}

			proxy->execOnUiThread([self, tileIndex, cancelled, image = std::move(image)] {
				if (self)
					self->onThumbnailMade(tileIndex, image, *cancelled);
			});
		});
	}
}

void CContactSheet::onThumbnailMade(const size_t tileIndex, const QImage& image, const bool cancelled)
{
	--_thumbnailsBeingMade;
	if (!cancelled)
	{
		Tile& tile = _tiles[tileIndex];
		if (!image.isNull())
			tile.thumbnail = image;
		else
			tile.failed = true;
		update(tileRect(tileIndex, width()));
	}
	startThumbnails();
}

bool CContactSheet::hasHeightForWidth() const
{
	return true;
}

int CContactSheet::heightForWidth(const int width) const
{
	if (_tiles.empty())
		return fontMetrics().height() * 3;

	return tileRect(_tiles.size() - 1, width).bottom() + 1;
}

QSize CContactSheet::sizeHint() const
{
	const int width = 4 * MinTileSize + 3 * TileSpacing;
	return { width, heightForWidth(width) };
}

QSize CContactSheet::minimumSizeHint() const
{
	return { MinTileSize / 2, fontMetrics().height() * 3 };
}

bool CContactSheet::event(QEvent* event)
{
	if (event->type() != QEvent::ToolTip)
		return QWidget::event(event);

	const auto* helpEvent = static_cast<QHelpEvent*>(event);
	for (size_t i = 0; i < _tiles.size(); ++i)
	{
		if (const QRect rect = tileRect(i, width()); rect.contains(helpEvent->pos()))
		{
			QToolTip::showText(helpEvent->globalPos(), QDir::toNativeSeparators(_tiles[i].file.path.mid(_source.folder.size())), this, rect);
			return true;
		}
	}
	QToolTip::hideText();
	return true;
}

void CContactSheet::paintEvent(QPaintEvent* event)
{
	QPainter painter(this);

	if (_tiles.empty())
	{
		painter.setPen(palette().color(QPalette::PlaceholderText));
		painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, emptySheetText());
		return;
	}

	const qreal dpr = devicePixelRatioF();
	for (size_t i = 0; i < _tiles.size(); ++i)
	{
		const QRect rect = tileRect(i, width());
		if (!rect.intersects(event->rect()))
			continue;

		Tile& tile = _tiles[i];
		if (tile.thumbnail.isNull())
		{
			painter.fillRect(rect, palette().alternateBase());
			if (tile.failed)
			{
				painter.setPen(palette().color(QPalette::PlaceholderText));
				painter.drawText(rect.adjusted(TileSpacing, TileSpacing, -TileSpacing, -TileSpacing), Qt::AlignCenter | Qt::TextWrapAnywhere,
					tile.file.path.sliced(tile.file.path.lastIndexOf('/') + 1));
			}
			continue;
		}

		// Never enlarged
		const QSize tilePixels = (QSizeF{ rect.size() } * dpr).toSize();
		QSize scaledSize = tile.thumbnail.size();
		if (scaledSize.width() > tilePixels.width() || scaledSize.height() > tilePixels.height())
			scaledSize = scaledSize.scaled(tilePixels, Qt::KeepAspectRatio).expandedTo({ 1, 1 });

		if (tile.scaledThumbnail.size() != scaledSize)
			tile.scaledThumbnail = tile.thumbnail.scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		tile.scaledThumbnail.setDevicePixelRatio(dpr);

		const QPointF halfSize{ scaledSize.width() / (2 * dpr), scaledSize.height() / (2 * dpr) };
		painter.drawImage(snappedToDevicePixel(painter, QRectF{ rect }.center() - halfSize), tile.scaledThumbnail);
	}
}

int CContactSheet::columnCount(const int sheetWidth) const
{
	return std::max(1, (sheetWidth + TileSpacing) / (MinTileSize + TileSpacing));
}

QRect CContactSheet::tileRect(const size_t index, const int sheetWidth) const
{
	const int columns = columnCount(sheetWidth);
	const int tileSize = std::max(1, (sheetWidth - (columns - 1) * TileSpacing) / columns);
	const int column = static_cast<int>(index) % columns;
	const int row = static_cast<int>(index) / columns;
	return { column * (tileSize + TileSpacing), row * (tileSize + TileSpacing), tileSize, tileSize };
}

QString CContactSheet::emptySheetText() const
{
	if (!_cancelled)
		return tr("The folder was closed");
	if (_fileChoice != FileChoice::Made)
		return {};

	return _source.hasOnlineOnlyPictures ? tr("The images and videos here are online-only") : tr("Nothing to show from the subfolders");
}
