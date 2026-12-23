#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QRgb>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <atomic>

class QImage;

// A Sixel sequence that draws a picture of `size` pixels with its top left corner at the cursor: the image scaled to fit, centred on the background.
// In up to 256 colours chosen for the picture, dithered. Empty when cancelled or when the image cannot be converted.
[[nodiscard]] QByteArray sixelImage(const QImage& image, QSize size, QRgb background, const std::atomic<bool>& cancelled);
