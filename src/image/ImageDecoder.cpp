#include "ImageDecoder.h"

#include "ExifOrientation.h"
#include "HeifDecoder.h"
#include "ImgJPEGDecoder.h"
#include "PngDecoder.h"

#include <cstring>

namespace
{
std::optional<ImageFrame> DecodeJpeg(const unsigned char* data, std::size_t size)
{
    ImgJPEGDecoder decoder;
    if (!decoder.Initialize(data, size) || decoder.is_cmyk() || !decoder.ConfigureOutput(1, 1, false))
    {
        return std::nullopt;
    }

    const int width = decoder.output_width();
    const int height = decoder.output_height();
    constexpr int kMaxPixels = 64 * 1024 * 1024;
    if (width > kMaxPixels / height)
    {
        return std::nullopt;
    }

    const auto orientation = exif::GetOrientation(decoder.exif_data(), decoder.exif_size());
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(width * height * 3);
    if (!decoder.Decode(pixels->data(), width * 3, false))
    {
        return std::nullopt;
    }

    const bool transpose = orientation >= 5;
    const int output_width = transpose ? height : width;
    const int output_height = transpose ? width : height;
    if (orientation > 1)
    {
        const bool flip_x = orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7;
        const bool flip_y = orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8;
        auto oriented = std::make_shared<ImageFrame::PixelBuffer>(pixels->size());
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const int u = transpose ? y : x;
                const int v = transpose ? x : y;
                const int dx = flip_x ? output_width - 1 - u : u;
                const int dy = flip_y ? output_height - 1 - v : v;
                std::memcpy(oriented->data() + (dy * output_width + dx) * 3, pixels->data() + (y * width + x) * 3, 3);
            }
        }
        pixels = std::move(oriented);
    }
    return ImageFrame::Create(output_width, output_height, output_width * 3, PixelFormat::Bgr8, RowOrder::TopDown,
                              pixels);
}
} // namespace

std::optional<ImageFrame> DecodeImage(const void* data, std::size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    if (bytes && size >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8)
    {
        return DecodeJpeg(bytes, size);
    }
    if (bytes && size >= 12 && std::memcmp(bytes + 4, "ftyp", 4) == 0)
    {
        return DecodeHeif(data, size);
    }
    return DecodePng(data, size);
}
