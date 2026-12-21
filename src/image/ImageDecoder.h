#pragma once

#include "IccTransform.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "Result.h"

Result<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback = nullptr,
                               ImageSize target = {});
