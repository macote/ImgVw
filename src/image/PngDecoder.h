#pragma once

#include "ImageFrame.h"

std::optional<ImageFrame> DecodePng(const void* data, std::size_t size);
