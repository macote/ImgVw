#pragma once

#include "ImageFrame.h"

std::optional<ImageFrame> DecodeHeif(const void* data, std::size_t size);
