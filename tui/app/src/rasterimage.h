#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QImage>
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
