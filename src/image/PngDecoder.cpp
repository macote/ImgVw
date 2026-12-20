#include "PngDecoder.h"

#include <png.h>

namespace
{
struct PngReader
{
    png_image image{};

    ~PngReader()
    {
        png_image_free(&image);
    }
};
} // namespace

std::optional<ImageFrame> DecodePng(const void* data, std::size_t size)
{
    PngReader reader;
    auto& image = reader.image;
    image.version = PNG_IMAGE_VERSION;
    if (!data || !size || !png_image_begin_read_from_memory(&image, data, size))
    {
        return std::nullopt;
    }

    // Bound the initial viewer's RGBA allocation to 256 MiB before computing the stride.
    constexpr std::size_t kMaxPixels = 64 * 1024 * 1024;
    if (!image.height || !image.width || image.width > kMaxPixels / image.height)
    {
        return std::nullopt;
    }

    image.format = PNG_FORMAT_RGBA;
    const std::size_t stride = image.width * 4;
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * image.height);
    if (!png_image_finish_read(&image, nullptr, pixels->data(), 0, nullptr))
    {
        return std::nullopt;
    }
    return ImageFrame::Create(image.width, image.height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
