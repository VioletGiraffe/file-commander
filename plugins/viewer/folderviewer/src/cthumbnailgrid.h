#pragma once

#include "foldersummary.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QTimer>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <memory>
#include <stddef.h>
#include <stdint.h>
#include <vector>

class CPluginProxy;

// A grid of the system's thumbnails of some of a folder's files: see chooseThumbnailGridFiles().
// The files are chosen and the thumbnails made on the application's thread pool, and only while the grid is active.
class CThumbnailGrid final : public QWidget
{
public:
	explicit CThumbnailGrid(CPluginProxy& proxy, QWidget* parent = nullptr);
	~CThumbnailGrid() override;

	// Keeps the tiles if the source is the same as before and none of them failed
	void setSource(ThumbnailGridSource source);
	void setActive(bool active);
	// Returns at once. Windows and macOS cannot cancel a thumbnail being made: its file stays open until it is done.
	void stop();

	[[nodiscard]] bool hasHeightForWidth() const override;
	[[nodiscard]] int heightForWidth(int width) const override;
	[[nodiscard]] QSize sizeHint() const override;
	[[nodiscard]] QSize minimumSizeHint() const override;

protected:
	bool event(QEvent* event) override;
	void paintEvent(QPaintEvent* event) override;

private:
	enum class FileChoice { NotMade, Running, Made };

	struct Tile
	{
		DatedPath file;
		QImage thumbnail; // As the system returned it, can be larger than requested
		QImage scaledThumbnail; // At the size it is painted at, in screen pixels. Made from thumbnail by paintEvent.
		bool failed = false;
	};

	void startWork();
	void chooseFiles();
	void showChosenFiles(std::vector<DatedPath> files);
	void startThumbnails();
	void onThumbnailMade(size_t tileIndex, const QImage& image, bool cancelled);

	[[nodiscard]] int columnCount(int gridWidth) const;
	[[nodiscard]] QRect tileRect(size_t index, int gridWidth) const;
	[[nodiscard]] QString emptyGridText() const;

private:
	CPluginProxy& _proxy;
	ThumbnailGridSource _source;
	FileChoice _fileChoice = FileChoice::NotMade;
	std::vector<Tile> _tiles;
	size_t _nextTileToRequest = 0;
	uint32_t _thumbnailsBeingMade = 0; // Those for earlier sources included
	// Shared with the tasks for the current source, and set when the grid drops them. Null when there is no source.
	std::shared_ptr<std::atomic_bool> _cancelled;
	QTimer _startTimer;
	bool _active = false;
};
