#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QImage>
#include <QRgb>
#include <QSize>
#include <QString>
RESTORE_COMPILER_WARNINGS

struct RasterImage
{
	QImage image; // Null on failure
	QByteArray format; // The format that recognized the content; empty when none did
	QString errorText; // Empty unless image is null
};

// Applies the EXIF orientation. Refuses SVG.
[[nodiscard]] RasterImage readRasterImage(const QString& path);

// The image scaled smoothly to the size, in sRGB, as premultiplied ARGB32. Null on failure.
[[nodiscard]] QImage scaledInSrgb(const QImage& image, QSize size);
// A premultiplied pixel over an opaque background
[[nodiscard]] QRgb compositedOver(QRgb background, QRgb premultiplied) noexcept;

// The extension is one of an image type Qt reads. A camera raw type counts only with a reader of its own: Qt's TIFF reader accepts the content.
[[nodiscard]] bool hasQtReadableImageExtension(const QString& path);
