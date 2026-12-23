#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

enum class RasterFormat
{
    Unknown,
    Bmp,
    Gif,
    Tiff,
    Icon
};

inline RasterFormat DetectRasterFormat(const unsigned char* data, std::size_t size)
{
    if (!data || size < 4)
    {
        return RasterFormat::Unknown;
    }
    if (size >= 14 && data[0] == 'B' && data[1] == 'M')
    {
        return RasterFormat::Bmp;
    }
    if (size >= 6 && (!std::memcmp(data, "GIF87a", 6) || !std::memcmp(data, "GIF89a", 6)))
    {
        return RasterFormat::Gif;
    }
    if (!std::memcmp(data, "II*\0", 4) || !std::memcmp(data, "MM\0*", 4) ||
        !std::memcmp(data, "II+\0", 4) || !std::memcmp(data, "MM\0+", 4))
    {
        return RasterFormat::Tiff;
    }
    if (size >= 6 && !std::memcmp(data, "\0\0\1\0", 4) && (data[4] || data[5]))
    {
        return RasterFormat::Icon;
    }
    return RasterFormat::Unknown;
}

// Reject oversized logical screens before invoking native GIF and BMP loaders.
inline bool ValidRasterHeader(RasterFormat format, const unsigned char* data, std::size_t size)
{
    const auto word = [data](std::size_t offset) -> std::uint32_t
    {
        return data[offset] | (data[offset + 1] << 8);
    };
    const auto dword = [word](std::size_t offset) { return word(offset) | (word(offset + 2) << 16); };
    std::uint32_t width{}, height{};
    if (format == RasterFormat::Gif)
    {
        if (size < 13)
        {
            return false;
        }
        width = word(6);
        height = word(8);
    }
    else if (format == RasterFormat::Bmp)
    {
        if (size < 26)
        {
            return false;
        }
        if (dword(14) == 12)
        {
            width = word(18);
            height = word(20);
        }
        else
        {
            width = dword(18);
            height = dword(22);
            if (height & 0x80000000U)
            {
                height = 0U - height;
            }
        }
    }
    else
    {
        return true;
    }
    return width && height && width <= (64U * 1024 * 1024) / height;
}
