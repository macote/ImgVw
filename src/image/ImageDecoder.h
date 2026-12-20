#pragma once

#include "ImageFrame.h"

std::optional<ImageFrame> DecodeImage(const void* data, std::size_t size);
