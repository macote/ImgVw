#pragma once

#include "ImageFrame.h"

std::optional<ImageFrame> DecodeIcon(const unsigned char* data, std::size_t size);
