#pragma once

#include "ImageFrame.h"
#include "IccTransform.h"

std::optional<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback = nullptr);
