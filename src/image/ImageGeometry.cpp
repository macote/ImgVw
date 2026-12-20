#include "ImageGeometry.h"

#include <algorithm>
#include <limits>

bool CalculateFitWithoutUpscaling(ImageSize source, ImageSize target, ImageSize* result)
{
    if (source.width <= 0 || source.height <= 0 || target.width <= 0 || target.height <= 0 || result == nullptr)
    {
        return false;
    }

    *result = source;
    if (source.width <= target.width && source.height <= target.height)
    {
        return true;
    }

    const auto width_scale = static_cast<double>(target.width) / source.width;
    const auto height_scale = static_cast<double>(target.height) / source.height;
    const auto scale = (std::min)(width_scale, height_scale);
    result->width = (std::max)(1, static_cast<int>(source.width * scale));
    result->height = (std::max)(1, static_cast<int>(source.height * scale));
    return true;
}

bool CalculatePackedStride(int width, int bytes_per_pixel, std::size_t alignment, std::size_t* stride)
{
    if (width <= 0 || bytes_per_pixel <= 0 || alignment == 0 || stride == nullptr)
    {
        return false;
    }

    const auto unsigned_width = static_cast<std::size_t>(width);
    const auto unsigned_bytes_per_pixel = static_cast<std::size_t>(bytes_per_pixel);
    if (unsigned_width > (std::numeric_limits<std::size_t>::max)() / unsigned_bytes_per_pixel)
    {
        return false;
    }

    const auto row_bytes = unsigned_width * unsigned_bytes_per_pixel;
    const auto remainder = row_bytes % alignment;
    const auto padding = remainder == 0 ? 0 : alignment - remainder;
    if (row_bytes > (std::numeric_limits<std::size_t>::max)() - padding)
    {
        return false;
    }

    *stride = row_bytes + padding;
    return true;
}
