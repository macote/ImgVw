#pragma once

#include <cstddef>

enum class DetectedImageFormat
{
    Unknown,
    JPEG,
    PNG,
    GIF,
    BMP,
    TIFF,
    ICO,
    HEIF
};

// Only inspect the prefix available to both mapped files and the Windows header probe.
inline constexpr std::size_t kImageProbeBytes = 4096;
DetectedImageFormat DetectImageFormat(const unsigned char* bytes, std::size_t size);
