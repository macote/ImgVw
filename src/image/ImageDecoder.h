#pragma once

#include "ImageFrame.h"
#include "JpegColor.h"

std::optional<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback = nullptr);
