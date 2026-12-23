#pragma once

#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "Result.h"

using HeifProgress = void (*)(int percent, void* context);

Result<ImageFrame> DecodeHeif(const void* data, std::size_t size, ImageSize target = {},
                              HeifProgress progress = nullptr, void* context = nullptr);
