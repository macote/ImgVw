#include "ImageFrame.h"

#include <limits>

namespace
{
std::size_t BytesPerPixel(PixelFormat format)
{
    switch (format)
    {
    case PixelFormat::Bgr8:
        return 3;
    case PixelFormat::Bgra8:
    case PixelFormat::Rgba8:
        return 4;
    }

    return 0;
}
} // namespace

std::optional<ImageFrame> ImageFrame::Create(int width, int height, std::size_t stride, PixelFormat format,
                                             RowOrder row_order, std::shared_ptr<const PixelBuffer> pixels)
{
    const auto bytes_per_pixel = BytesPerPixel(format);
    if (width <= 0 || height <= 0 || bytes_per_pixel == 0 || pixels == nullptr)
    {
        return std::nullopt;
    }

    const auto unsigned_width = static_cast<std::size_t>(width);
    const auto unsigned_height = static_cast<std::size_t>(height);
    if (unsigned_width > (std::numeric_limits<std::size_t>::max)() / bytes_per_pixel)
    {
        return std::nullopt;
    }

    const auto minimum_stride = unsigned_width * bytes_per_pixel;
    if (stride < minimum_stride || stride > (std::numeric_limits<std::size_t>::max)() / unsigned_height)
    {
        return std::nullopt;
    }

    if (pixels->size() < stride * unsigned_height)
    {
        return std::nullopt;
    }

    return ImageFrame(width, height, stride, format, row_order, std::move(pixels));
}
