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

bool CheckOrientation(const char* path, bool rotated)
{
    std::ifstream input(path, std::ios::binary);
    const std::vector<char> data(std::istreambuf_iterator<char>{input}, {});
    // Both HEVC planes are padded to 64x64 and cropped to 32x24 before irot or imir.
    for (const int divisor : {1, 2})
    {
        const int width = rotated ? 24 : 32;
        const int height = rotated ? 32 : 24;
        const auto frame = DecodeImage(data.data(), data.size(), nullptr, {32 / divisor, 32 / divisor});
        if (!frame || frame->width() != width / divisor || frame->height() != height / divisor ||
            frame->source_width() != width || frame->source_height() != height)
        {
            return false;
        }
        for (int y = 0; y < frame->height(); ++y)
        {
            for (int x = 0; x < frame->width(); ++x)
            {
                const bool blue = rotated ? x < frame->width() / 2 : y < frame->height() / 2;
                const auto* pixel = frame->pixels()->data() + y * frame->stride() + 4 * x;
                if (pixel[0] != (blue ? 0 : 255) || pixel[1] != 0 || pixel[2] != (blue ? 255 : 0) ||
                    pixel[3] != (blue ? 128 : 255))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 6 || !TestEmbeddedProfile(argv[2]))
    {
        std::cerr << "HEIF ICC conversion, alpha or fallback failed.\n";
        return 1;
    }

    if (!CheckOrientation(argv[3], true) || !CheckOrientation(argv[4], false))
    {
        std::cerr << "HEIF crop, rotation, mirror or alpha alignment failed.\n";
        return 1;
    }

    // The pinned HEVC-only build lacks AV1. Distribution builds may provide that decoder.
    std::ifstream av1_input(argv[5], std::ios::binary);
    const std::vector<char> av1(std::istreambuf_iterator<char>{av1_input}, {});
    const auto optional_codec = DecodeImage(av1.data(), av1.size());
    if (optional_codec ? optional_codec->width() != 32 || optional_codec->height() != 24
                       : optional_codec.Error().code != ErrorCode::UnsupportedFormat)
    {
        std::cerr << "HEIF codec availability was not reported correctly.\n";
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
