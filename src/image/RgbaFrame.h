#pragma once

#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgResampler.h"

// Input contains complete, tightly packed RGBA pixels.
void UnpremultiplyRgba8(std::uint8_t* pixels, std::size_t count);

// Returns no frame if the input already fits or the resampler cannot fit it within its working limits.
std::optional<ImageFrame> TryDownscaleRgba(const std::uint8_t* pixels, std::size_t stride, ImageSize source,
                                           ImageSize target, ImgResampler::AlphaMode alpha);

// Fit straight-alpha RGBA using premultiplied samples to avoid fringes along transparent edges.
std::optional<ImageFrame> FitRgbaFrame(std::optional<ImageFrame> frame, ImageSize target);
