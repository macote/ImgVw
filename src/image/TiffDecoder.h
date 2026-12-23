#pragma once

#include "ImageFrame.h"

std::optional<ImageFrame> DecodeTiff(const unsigned char* data, std::size_t size);
