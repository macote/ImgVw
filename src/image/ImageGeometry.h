#pragma once

#include <cstddef>

struct ImageSize
{
    int width{};
    int height{};
};

bool CalculateFitWithoutUpscaling(ImageSize source, ImageSize target, ImageSize* result);
bool CalculatePackedStride(int width, int bytes_per_pixel, std::size_t alignment, std::size_t* stride);
