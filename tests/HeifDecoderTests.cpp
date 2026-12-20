#include "ImageDecoder.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

namespace
{
bool CheckLinearImage(const std::vector<char>& data, bool managed)
{
    const auto frame = DecodeImage(data.data(), data.size());
    if (!frame || frame->width() != 32 || frame->height() != 24 || frame->format() != PixelFormat::Rgba8 ||
        frame->stride() != 128 || frame->row_order() != RowOrder::TopDown)
    {
        return false;
    }

    // Linear sRGB (128, 64, 32) maps to (188, 137, 99) with the sRGB transfer curve.
    const auto& pixels = *frame->pixels();
    for (std::size_t i = 0; i < pixels.size(); i += 4)
    {
        const int alpha = i < 12 * frame->stride() ? 255 : 128;
        if (std::abs(pixels[i] - (managed ? 188 : 128)) > 1 ||
            std::abs(pixels[i + 1] - (managed ? 137 : 64)) > 1 ||
            std::abs(pixels[i + 2] - (managed ? 99 : 32)) > 1 || pixels[i + 3] != alpha)
        {
            return false;
        }
    }
    return true;
}

bool TestEmbeddedProfile(const char* path)
{
    // heif-enc -L --premultiplied-alpha with a linear RGB ICC profile. The bottom half stores (64, 32, 16, 128).
    std::ifstream input(path, std::ios::binary);
    std::vector<char> data(std::istreambuf_iterator<char>{input}, {});
    if (!CheckLinearImage(data, true))
    {
        return false;
    }

    // Replace the ICC header's color space, then break its signature. Both must use libheif's default output.
    const char signature[] = "acsp";
    auto marker = std::search(data.begin(), data.end(), signature, signature + 4);
    if (marker == data.end() || marker - data.begin() < 20)
    {
        return false;
    }
    std::copy_n("GRAY", 4, marker - 20);
    if (!CheckLinearImage(data, false))
    {
        return false;
    }
    std::copy_n("RGB ", 4, marker - 20);
    *marker = 'X';
    return CheckLinearImage(data, false);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 3 || !TestEmbeddedProfile(argv[2]))
    {
        std::cerr << "HEIF ICC conversion, alpha or fallback failed.\n";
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
