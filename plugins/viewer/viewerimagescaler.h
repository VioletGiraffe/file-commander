#pragma once

#include "plugininterface/cpluginproxy.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "resize/qimage_resize.h"
#include "utils/imagescaling.h"


#include <functional>

[[nodiscard]] inline ImageProcessing::ResizeKernel resizeKernel(ScaleFilter filter)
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

// The image scaler of a viewer plugin's image views. proxy must outlive every copy of the scaler: the plugin proxy outlives every viewer.
[[nodiscard]] inline ImageScaleFunction viewerImageScaler(CPluginProxy& proxy)
{
	return [proxy = &proxy](QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter) {
		ImageProcessing::resizeWithQtFallback(dest, source, srcRect, std::bind_front(&CPluginProxy::parallelFor, proxy), resizeKernel(filter));
	};
}
