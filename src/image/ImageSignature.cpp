#include "ImageSignature.h"
#include "RasterFormat.h"

#include <cstring>

namespace
{
bool StartsWith(const unsigned char* bytes, std::size_t byte_count, const unsigned char* signature,
                std::size_t signature_size)
{
    return byte_count >= signature_size && std::memcmp(bytes, signature, signature_size) == 0;
}

bool IsHeifBrand(const unsigned char* brand)
{
    static const unsigned char brands[][4] = {
        {'h', 'e', 'i', 'c'}, {'h', 'e', 'i', 'x'}, {'h', 'e', 'v', 'c'}, {'h', 'e', 'v', 'x'}, {'h', 'e', 'i', 'm'},
        {'h', 'e', 'i', 's'}, {'h', 'e', 'v', 'm'}, {'h', 'e', 'v', 's'}, {'m', 'i', 'f', '1'}, {'m', 's', 'f', '1'}};

    for (const auto& candidate : brands)
    {
        if (std::memcmp(brand, candidate, sizeof(candidate)) == 0)
        {
            return true;
        }
    }

    return false;
}

bool HasHeifBrand(const unsigned char* bytes, std::size_t byte_count)
{
    if (byte_count < 12 || std::memcmp(bytes + 4, "ftyp", 4) != 0)
    {
        return false;
    }

    auto box_size = (static_cast<std::size_t>(bytes[0]) << 24) | (static_cast<std::size_t>(bytes[1]) << 16) |
                    (static_cast<std::size_t>(bytes[2]) << 8) | static_cast<std::size_t>(bytes[3]);
    std::size_t major = 8;
    if (box_size == 1)
    {
        if (byte_count < 20)
        {
            return false;
        }
        // Extended ftyp boxes have a 64-bit size before the major brand.
        major = 16;
        box_size = 0;
        for (std::size_t i = 8; i < 16 && box_size < byte_count; ++i)
        {
            box_size = (box_size << 8) | bytes[i];
        }
    }
    else if (box_size == 0)
    {
        box_size = byte_count;
    }
    if (box_size < major + 4)
    {
        return false;
    }
    if (IsHeifBrand(bytes + major))
    {
        return true;
    }

    // Skip the minor version. Compatible brands must stay inside the declared box.
    const auto end = box_size < byte_count ? box_size : byte_count;
    for (std::size_t offset = major + 8; offset + 4 <= end; offset += 4)
    {
        if (IsHeifBrand(bytes + offset))
        {
            return true;
        }
    }

    return false;
}
} // namespace

DetectedImageFormat DetectImageFormat(const unsigned char* bytes, std::size_t byte_count)
{
    if (bytes == nullptr || byte_count == 0)
    {
        return DetectedImageFormat::Unknown;
    }

    const unsigned char jpeg_signature[] = {0xFF, 0xD8, 0xFF};
    if (StartsWith(bytes, byte_count, jpeg_signature, sizeof(jpeg_signature)))
    {
        return DetectedImageFormat::JPEG;
    }

    const unsigned char png_signature[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (StartsWith(bytes, byte_count, png_signature, sizeof(png_signature)))
    {
        return DetectedImageFormat::PNG;
    }

    switch (DetectRasterFormat(bytes, byte_count))
    {
    case RasterFormat::Gif:
        return DetectedImageFormat::GIF;
    case RasterFormat::Bmp:
        return DetectedImageFormat::BMP;
    case RasterFormat::Tiff:
        return DetectedImageFormat::TIFF;
    case RasterFormat::Icon:
        return DetectedImageFormat::ICO;
    case RasterFormat::Unknown:
        break;
    }

    if (HasHeifBrand(bytes, byte_count < kImageProbeBytes ? byte_count : kImageProbeBytes))
    {
        return DetectedImageFormat::HEIF;
    }

    return DetectedImageFormat::Unknown;
}
