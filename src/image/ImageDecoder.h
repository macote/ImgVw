#pragma once

#include "IccTransform.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"

std::optional<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback = nullptr,
                                      ImageSize target = {});
