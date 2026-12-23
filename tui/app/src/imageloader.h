#pragma once

#include "imagecells.h"
#include "rasterimage.h"


// Submodule includes
#include "threading/cinterruptablethread.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <optional>
#include <vector>

// Where an image is shown, and how
struct ImagePlace
{
	int columns = 0, rows = 0;
	QRgb background = 0;
	ImageGlyphs glyphs = ImageGlyphs::AllBlocks;
	QSize sixelCellSize; // In pixels. Empty on a terminal without Sixel.

	bool operator==(const ImagePlace&) const = default;
};

// An image fitted into its place: in Sixel if it was shrunk and the terminal has Sixel, otherwise in glyphs
struct ImagePicture
{
	ImageCells cells; // With Sixel, only the number of columns and rows
	QByteArray sixel; // Empty for a picture in glyphs
};

// Reads images and makes their pictures on a thread, one at a time, for clients that poll for the results.
// Call from one thread only. Only stop() and the destructor wait for the image in progress: Qt cannot stop reading one.
class CImageLoader
{
public:
	struct Request
	{
		QString path; // Read if there is no image
		QImage image;
		ImagePlace place;
	};

	struct Result
	{
		std::optional<RasterImage> file; // Unless the request had the image
		ImagePicture picture;
	};

	// Drops the client's earlier request. The newest request is served first.
	void request(const void* client, Request request);
	void cancel(const void* client);
	// The result of the client's request, once. Also starts the next request, so clients must keep calling it.
	[[nodiscard]] std::optional<Result> takeResult(const void* client);
	// Drops every request
	void stop();

private:
	struct WaitingRequest { const void* client; Request request; };
	struct ReadyResult { const void* client; Result result; };

	void collectResultAndStartNext();

private:
	std::vector<WaitingRequest> _waiting; // The newest last
	std::vector<ReadyResult> _ready;
	const void* _servedClient = nullptr; // Null while the thread's result is not wanted

	Result _result; // A failure until the thread replaces it, which it does before it sets _finished
	std::atomic<bool> _finished{ false };
	CInterruptableThread _thread{ "Image loader" }; // Last: destroyed first, joining before the fields it writes are gone
};
