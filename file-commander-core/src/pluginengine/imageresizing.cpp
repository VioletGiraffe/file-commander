#include "imageresizing.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "resize/qimage_resize.h"

[[nodiscard]] static ImageProcessing::ResizeKernel resizeKernel(ScaleFilter filter)
{
	using ImageProcessing::ResizeKernel;
	switch (filter)
	{
	case ScaleFilter::Auto: return ResizeKernel::Auto;
	case ScaleFilter::NearestNeighbor: return ResizeKernel::NearestNeighbor;
	case ScaleFilter::Area: return ResizeKernel::Area;
	case ScaleFilter::Bicubic: return ResizeKernel::CatmullRom;
	case ScaleFilter::Lanczos3: return ResizeKernel::Lanczos3;
	}

	assert_unconditional_r("Unknown ScaleFilter");
	return ResizeKernel::Auto;
}

void resizeImage(QImage& dest, const QImage& source, const QRect& srcRect, const ScaleFilter filter,
	const std::function<void(size_t count, const std::function<void(size_t)>& fn)>& parallelFor)
{
	ImageProcessing::resizeWithQtFallback(dest, source, srcRect, parallelFor, resizeKernel(filter));
}
