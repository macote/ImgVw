#include "PngDecoder.h"
#include "RgbaFrame.h"
#include "support/PngSamples.h"

#include <cstdlib>
#include <iostream>

namespace
{
using png_samples::Bytes;
using png_samples::MakePng;
using png_samples::Metadata;

bool Check(Metadata metadata, const Bytes& expected, int type = PNG_COLOR_TYPE_RGBA, int depth = 8,
           int interlace = PNG_INTERLACE_NONE)
{
    const auto data = MakePng(metadata, type, depth, interlace);
    const auto frame = DecodePng(data.data(), data.size());
    if (!frame || frame->pixels()->size() != 4)
    {
        std::cerr << "PNG decode failed for metadata " << static_cast<int>(metadata) << " and type " << type << '\n';
        return false;
    }
    for (std::size_t i = 0; i < 4; ++i)
    {
        if (std::abs((*frame->pixels())[i] - expected[i]) > (i == 3 ? 0 : 1))
        {
            std::cerr << "Unexpected channel " << i << " for metadata " << static_cast<int>(metadata)
                      << " and type " << type << ": " << int((*frame->pixels())[i]) << '\n';
            return false;
        }
    }
    return true;
}
} // namespace

int RunPngDecoderTests()
{
    const Bytes linear{188, 137, 99, 77};
    if (!Check(Metadata::None, {128, 64, 32, 77}) || !Check(Metadata::Srgb, {128, 64, 32, 77}) ||
        !Check(Metadata::Gamma, linear) || !Check(Metadata::DisplayP3, {197, 135, 93, 77}) ||
        !Check(Metadata::BrokenIcc, linear) || !Check(Metadata::Icc, linear) ||
        !Check(Metadata::Icc, {188, 188, 188, 77}, PNG_COLOR_TYPE_GRAY_ALPHA) ||
        !Check(Metadata::Icc, {188, 137, 99, 255}, PNG_COLOR_TYPE_RGB, 16) ||
        !Check(Metadata::Icc, linear, PNG_COLOR_TYPE_RGBA, 16) ||
        !Check(Metadata::Icc, linear, PNG_COLOR_TYPE_PALETTE, 8, PNG_INTERLACE_ADAM7))
    {
        return 1;
    }

    const auto palette = png_samples::InterlacedPalette();
    const auto diagonal = DecodePng(palette.data(), palette.size());
    if (!diagonal || diagonal->width() != 9 || diagonal->height() != 9)
    {
        return 1;
    }
    for (int y = 0; y < 9; ++y)
    {
        for (int x = 0; x < 9; ++x)
        {
            const auto* pixel = diagonal->pixels()->data() + y * diagonal->stride() + x * 4;
            if (pixel[0] != (x == y ? 0 : 255) || pixel[2] != (x == y ? 255 : 0) || pixel[3] != pixel[0])
            {
                return 1;
            }
        }
    }

    const auto edge = png_samples::TransparentEdge();
    const auto fitted = FitRgbaFrame(DecodePng(edge.data(), edge.size()), {1, 1});
    if (!fitted || fitted->source_width() != 2 || fitted->source_height() != 1 ||
        *fitted->pixels() != Bytes{255, 0, 0, 128})
    {
        return 1;
    }

    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = 1;
    image.height = 2;
    image.format = PNG_FORMAT_RGBA;
    const ImageFrame::PixelBuffer pixels{255, 0, 0, 255, 0, 0, 255, 128};
    unsigned char encoded[1024]{};
    png_alloc_size_t size = sizeof(encoded);
    if (!png_image_write_to_memory(&image, encoded, &size, 0, pixels.data(), 0, nullptr))
    {
        return 1;
    }

    const auto frame = DecodePng(encoded, size);
    if (!frame || frame->width() != 1 || frame->height() != 2 || frame->stride() != 4 ||
        frame->format() != PixelFormat::Rgba8 || frame->row_order() != RowOrder::TopDown || *frame->pixels() != pixels)
    {
        return 1;
    }
    return DecodePng(nullptr, 0) || DecodePng(encoded, size / 2) || DecodePng(pixels.data(), pixels.size());
}

#ifndef _WIN32
int main()
{
    return RunPngDecoderTests();
}
#endif
