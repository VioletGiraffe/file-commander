#include "cthumbnailgrid.h"

#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QToolTip>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>

static constexpr size_t MaxTiles = 24;
// Quick view shows a folder per cursor move: only the folder the cursor stops on gets its thumbnails
static constexpr std::chrono::milliseconds StartDelay{ 150 };

static constexpr int MinTileSize = 150;
static constexpr int TileSpacing = 6;
// Tiles are seldom wider than this, the systems' thumbnail caches store this size, and it is one of the file list's sizes
static constexpr int ThumbnailSize = 256;
// The application makes no more than this at once. A request can't be withdrawn, so more would only pile up when the folder changes.
static constexpr uint32_t MaxThumbnailsAwaited = 4;

CThumbnailGrid::CThumbnailGrid(CPluginProxy& proxy, QWidget* parent) :
	QWidget(parent),
	_proxy{ proxy }
{
	QSizePolicy policy{ QSizePolicy::Preferred, QSizePolicy::Preferred };
	policy.setHeightForWidth(true);
	setSizePolicy(policy);

	_startTimer.setSingleShot(true);
	_startTimer.setInterval(StartDelay);
	connect(&_startTimer, &QTimer::timeout, this, &CThumbnailGrid::startWork);
}

CThumbnailGrid::~CThumbnailGrid()
{
	stop();
}

void CThumbnailGrid::setSource(ThumbnailGridSource source)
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

void CThumbnailGrid::setActive(const bool active)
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

void CThumbnailGrid::stop()
{
	_startTimer.stop();
	if (_cancelled)
		*_cancelled = true;
	_cancelled.reset();
	_nextTileToRequest = _tiles.size();
	if (_fileChoice == FileChoice::Running)
		_fileChoice = FileChoice::NotMade;
}

void CThumbnailGrid::startWork()
{
	if (_fileChoice == FileChoice::NotMade)
		chooseFiles();
	else
		startThumbnails();
}

void CThumbnailGrid::chooseFiles()
{
	_fileChoice = FileChoice::Running;
	_proxy.enqueue([this, proxy = &_proxy, source = _source, cancelled = _cancelled]() mutable {
		if (*cancelled)
			return;

		std::vector<CFileSystemObject> files; // Made here: it accesses the disk
		for (const DatedPath& file : chooseThumbnailGridFiles(std::move(source), MaxTiles, [&cancelled] { return cancelled->load(); }))
			files.emplace_back(file.path);
		proxy->execOnUiThread([this, cancelled, files = std::move(files)] {
			// Not cancelled: the grid is alive and still shows this source
			if (!*cancelled)
				showChosenFiles(files);
		});
	});
}

void CThumbnailGrid::showChosenFiles(const std::vector<CFileSystemObject>& files)
{
	_fileChoice = FileChoice::Made;
	for (const CFileSystemObject& file : files)
		_tiles.push_back({ .file = file });
	updateGeometry();
	update();
	startThumbnails();
}

void CThumbnailGrid::startThumbnails()
{
	// At the highest screen scale: sharp after the window moves to another screen too. Rounded as the file list does, to share the thumbnails.
	const int pixelSize = qRound(ThumbnailSize * qGuiApp->devicePixelRatio());
	while (_active && _nextTileToRequest < _tiles.size() && _thumbnailsAwaited < MaxThumbnailsAwaited)
	{
		const size_t tileIndex = _nextTileToRequest++;
		++_thumbnailsAwaited;
		_proxy.requestThumbnail(_tiles[tileIndex].file, pixelSize, [self = QPointer{ this }, tileIndex, cancelled = _cancelled](const QIcon& thumbnail) {
			if (self)
				self->onThumbnailReady(tileIndex, thumbnail, *cancelled);
		});
	}
}

void CThumbnailGrid::onThumbnailReady(const size_t tileIndex, const QIcon& thumbnail, const bool cancelled)
{
	--_thumbnailsAwaited;
	if (!cancelled)
	{
		Tile& tile = _tiles[tileIndex];
		tile.thumbnail = thumbnail;
		tile.failed = thumbnail.isNull();
		update(tileRect(tileIndex, width()));
	}
	startThumbnails();
}

bool CThumbnailGrid::hasHeightForWidth() const
{
	return true;
}

int CThumbnailGrid::heightForWidth(const int width) const
{
	if (_tiles.empty())
		return fontMetrics().height() * 3;

	return tileRect(_tiles.size() - 1, width).bottom() + 1;
}

QSize CThumbnailGrid::sizeHint() const
{
	const int width = 4 * MinTileSize + 3 * TileSpacing;
	return { width, heightForWidth(width) };
}

QSize CThumbnailGrid::minimumSizeHint() const
{
	return { MinTileSize / 2, fontMetrics().height() * 3 };
}

bool CThumbnailGrid::event(QEvent* event)
{
	if (event->type() != QEvent::ToolTip)
		return QWidget::event(event);

	const auto* helpEvent = static_cast<QHelpEvent*>(event);
	for (size_t i = 0; i < _tiles.size(); ++i)
	{
		if (const QRect rect = tileRect(i, width()); rect.contains(helpEvent->pos()))
		{
			const QString path = QDir::toNativeSeparators(_tiles[i].file.fullAbsolutePath().mid(_source.folder.size()));
			QToolTip::showText(helpEvent->globalPos(), QString{ "<qt>" + path.toHtmlEscaped() + "</qt>" }, this, rect);
			return true;
		}
	}
	QToolTip::hideText();
	return true;
}

void CThumbnailGrid::paintEvent(QPaintEvent* event)
{
	QPainter painter(this);

	if (_tiles.empty())
	{
		painter.setPen(palette().color(QPalette::PlaceholderText));
		painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, emptyGridText());
		return;
	}

	for (size_t i = 0; i < _tiles.size(); ++i)
	{
		const QRect rect = tileRect(i, width());
		if (!rect.intersects(event->rect()))
			continue;

		const Tile& tile = _tiles[i];
		if (tile.thumbnail.isNull())
		{
			painter.fillRect(rect, palette().alternateBase());
			if (tile.failed)
			{
				painter.setPen(palette().color(QPalette::PlaceholderText));
				painter.drawText(rect.adjusted(TileSpacing, TileSpacing, -TileSpacing, -TileSpacing), Qt::AlignCenter | Qt::TextWrapAnywhere,
					tile.file.fullName().toString());
			}
			continue;
		}

		tile.thumbnail.paint(&painter, rect);
	}
}

int CThumbnailGrid::columnCount(const int gridWidth) const
{
	return std::max(1, (gridWidth + TileSpacing) / (MinTileSize + TileSpacing));
}

QRect CThumbnailGrid::tileRect(const size_t index, const int gridWidth) const
{
	const int columns = columnCount(gridWidth);
	const int tileSize = std::max(1, (gridWidth - (columns - 1) * TileSpacing) / columns);
	const int column = static_cast<int>(index) % columns;
	const int row = static_cast<int>(index) / columns;
	return { column * (tileSize + TileSpacing), row * (tileSize + TileSpacing), tileSize, tileSize };
}

QString CThumbnailGrid::emptyGridText() const
{
	if (!_cancelled)
		return tr("The folder was closed");
	if (_fileChoice != FileChoice::Made)
		return {};

	return _source.hasOnlineOnlyPictures ? tr("The images and videos here are online-only") : tr("Nothing to show from the subfolders");
}
