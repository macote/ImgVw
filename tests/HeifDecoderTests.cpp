#include "ImageDecoder.h"

#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }

    // Lossless HEVC fixture made with heif-enc -L from a 32x24 RGBA PNG.
    std::ifstream input(argv[1], std::ios::binary);
    const std::vector<char> data(std::istreambuf_iterator<char>{input}, {});
    const auto frame = DecodeImage(data.data(), data.size());
    if (!frame || frame->width() != 32 || frame->height() != 24 || frame->stride() != 128 ||
        frame->format() != PixelFormat::Rgba8 || frame->row_order() != RowOrder::TopDown)
    {
        std::cerr << "Expected a 32x24 RGBA frame. Check libheif HEVC decoder availability.\n";
        return 1;
    }

    const auto& pixels = *frame->pixels();
    for (std::size_t i = 0; i < pixels.size(); i += 4)
    {
        const bool top = i < 12 * frame->stride();
        if (pixels[i] != (top ? 255 : 0) || pixels[i + 1] != 0 || pixels[i + 2] != (top ? 0 : 255) ||
            pixels[i + 3] != (top ? 255 : 128))
        {
            std::cerr << "Expected opaque red above translucent blue.\n";
            return 1;
        }
    }

    if (DecodeImage(data.data(), 12) || DecodeImage(data.data(), data.size() / 2))
    {
        std::cerr << "Accepted a truncated HEIC file.\n";
        return 1;
    }
    return 0;
}
