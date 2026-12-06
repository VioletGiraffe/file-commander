#include "csystempreviewer.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "system/systemthumbnail.hpp"


#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>

QImage CSystemPreviewer::thumbnail(const QString& path, const int requestedSize)
{
	assert_and_return_r(requestedSize > 0, {});

	const std::optional<SystemThumbnail> thumbnail = systemThumbnail(std::filesystem::path{ path.toStdU16String() }.make_preferred(), static_cast<uint32_t>(requestedSize), ThumbnailSource::CacheOrExtract);
	if (!thumbnail)
		return {};

	QImage image{ static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied };
	if (image.isNull()) // Out of memory
		return {};

	const size_t rowBytes = thumbnail->width * sizeof(uint32_t);
	for (uint32_t row = 0; row < thumbnail->height; ++row)
		std::memcpy(image.scanLine(static_cast<int>(row)), thumbnail->pixels.data() + static_cast<size_t>(row) * thumbnail->width, rowBytes);

	return image;
}
