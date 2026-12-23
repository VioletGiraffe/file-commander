#include "imageloader.h"
#include "sixelimage.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "utility/on_scope_exit.hpp"


#include <algorithm>
#include <exception>
#include <string>
#include <utility>

// Empty when cancelled
[[nodiscard]] static ImagePicture imagePicture(const QImage& image, const ImagePlace& place, const std::atomic<bool>& cancelled)
{
	if (const ImageFit fit = fitImage(image.size(), place.columns, place.rows); fit.shrunk && !place.sixelCellSize.isEmpty())
	{
		ImagePicture picture{ .cells = { .columns = fit.columns, .rows = fit.rows(), .cells = {} }, .sixel = {} };
		picture.sixel = sixelImage(image, { fit.columns * place.sixelCellSize.width(), fit.rows() * place.sixelCellSize.height() }, place.background, cancelled);
		if (!picture.sixel.isEmpty())
			return picture;
	}
	if (cancelled)
		return {};
	return { .cells = imageCells(image, place.columns, place.rows, place.background, place.glyphs), .sixel = {} };
}

[[nodiscard]] static CImageLoader::Result resultOf(const CImageLoader::Request& request, const std::atomic<bool>& cancelled)
{
	if (!request.image.isNull())
		return { .file = {}, .picture = imagePicture(request.image, request.place, cancelled) };

	CImageLoader::Result result{ .file = readRasterImage(request.path), .picture = {} };
	if (!cancelled)
		result.picture = imagePicture(result.file->image, request.place, cancelled);
	return result;
}

void CImageLoader::request(const void* const client, Request request)
{
	cancel(client);
	_waiting.push_back({ client, std::move(request) });
	collectResultAndStartNext();
}

void CImageLoader::cancel(const void* const client)
{
	std::erase_if(_waiting, [client](const WaitingRequest& waiting) { return waiting.client == client; });
	std::erase_if(_ready, [client](const ReadyResult& ready) { return ready.client == client; });
	if (_servedClient == client)
	{
		_servedClient = nullptr;
		_thread.requestCancellation();
	}
}

std::optional<CImageLoader::Result> CImageLoader::takeResult(const void* const client)
{
	collectResultAndStartNext();
	const auto ready = std::ranges::find(_ready, client, &ReadyResult::client);
	if (ready == _ready.end())
		return std::nullopt;

	std::optional<Result> result{ std::move(ready->result) };
	_ready.erase(ready);
	return result;
}

void CImageLoader::stop()
{
	_waiting.clear();
	_ready.clear();
	_servedClient = nullptr;
	_thread.requestCancellation();
	_thread.join();
}

void CImageLoader::collectResultAndStartNext()
{
	if (_thread.joinable())
	{
		if (!_finished)
			return;

		_thread.join();
		Result result = std::exchange(_result, {});
		if (_servedClient)
			_ready.push_back({ std::exchange(_servedClient, nullptr), std::move(result) });
	}
	if (_waiting.empty())
		return;

	WaitingRequest next = std::move(_waiting.back());
	_waiting.pop_back();
	_servedClient = next.client;
	_result = {};
	if (next.request.image.isNull())
		_result.file = RasterImage{ .errorText = QStringLiteral("The image could not be loaded") };
	_finished = false;
	try
	{
		_thread.start([this, request{ std::move(next.request) }](const std::atomic<bool>& cancelled) {
			EXEC_ON_SCOPE_EXIT([this] { _finished = true; }); // Also on an exception, which the thread logs
			_result = resultOf(request, cancelled);
		});
	}
	catch (const std::exception& e)
	{
		log_unconditional_r(std::string{ "The image loader's thread failed to start: " } + e.what());
		_ready.push_back({ std::exchange(_servedClient, nullptr), std::exchange(_result, {}) });
	}
}
