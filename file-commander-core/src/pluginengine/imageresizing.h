#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "utils/imagescaling.h"


DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QRect>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <stddef.h>

// An ImageScaleFunction through the image-processing library, or through Qt for a pixel format or a CPU the library does not support. Thread-safe.
// parallelFor: runs the function for every index below the count, and returns once all of them are done. Empty to resize on the calling thread.
void resizeImage(QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter,
	const std::function<void(size_t count, const std::function<void(size_t)>& fn)>& parallelFor = {});
