#include "IconDecoder.h"

#include "PngDecoder.h"
#include "RasterFormat.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace
{
using Byte = unsigned char;

unsigned Read16(const Byte* p)
{
    return p[0] | (p[1] << 8);
}

std::uint32_t Read32(const Byte* p)
{
    return Read16(p) | (Read16(p + 2) << 16);
}

std::uint32_t ReadBigEndian32(const Byte* p)
{
    return (std::uint32_t{p[0]} << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

struct Entry
{
    const Byte* data;
    std::size_t size;
    unsigned width;
    unsigned height;
    unsigned depth;
};

std::optional<ImageFrame> DecodeDib(const Entry& entry)
{
    const auto* data = entry.data;
    const auto width = entry.width;
    const auto height = entry.height;
    const auto header = Read32(data);
    if (header < 40 || header > entry.size || Read32(data + 4) != width || Read32(data + 8) != height * 2 ||
        Read16(data + 12) != 1 || Read32(data + 16) != 0)
    {
        return std::nullopt;
    }
    const auto bits = Read16(data + 14);
    if (bits != 1 && bits != 4 && bits != 8 && bits != 16 && bits != 24 && bits != 32)
    {
        return std::nullopt;
    }
    auto colors = Read32(data + 32);
    if (bits <= 8 && colors == 0)
    {
        colors = 1U << bits;
    }
    if (colors > 256 || colors > (entry.size - header) / 4)
    {
        return std::nullopt;
    }
    const auto* palette = data + header;
    const auto* bitmap = palette + colors * 4;
    const auto pitch = ((width * bits + 31) / 32) * 4;
    const auto mask_pitch = ((width + 31) / 32) * 4;
    const auto remaining = entry.size - header - colors * 4;
    if (remaining < pitch * height)
    {
        return std::nullopt;
    }
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(width * height * 4);
    bool has_alpha = false;
    for (unsigned y = 0; y < height; ++y)
    {
        const auto* row = bitmap + (height - y - 1) * pitch;
        for (unsigned x = 0; x < width; ++x)
        {
            Byte rgb555[3]{};
            const Byte* color{};
            if (bits <= 8)
            {
                const auto index = (row[x * bits / 8] >> (8 - bits - x * bits % 8)) & ((1U << bits) - 1);
                if (index >= colors)
                {
                    return std::nullopt;
                }
                color = palette + 4 * index;
            }
            else if (bits == 16)
            {
                const auto packed = Read16(row + x * 2);
                for (unsigned c = 0; c < 3; ++c)
                {
                    rgb555[c] = static_cast<Byte>((((packed >> (c * 5)) & 31) * 255 + 15) / 31);
                }
                color = rgb555;
            }
            else
            {
                color = row + x * (bits / 8);
            }
            auto* dest = pixels->data() + (y * width + x) * 4;
            dest[0] = color[2];
            dest[1] = color[1];
            dest[2] = color[0];
            dest[3] = bits == 32 ? color[3] : 0;
            has_alpha |= dest[3] != 0;
        }
    }
    // Legacy 32-bit icons leave alpha zero and use the same AND mask as indexed icons.
    if (!has_alpha)
    {
        if (remaining < (pitch + mask_pitch) * height)
        {
            return std::nullopt;
        }
        for (unsigned y = 0; y < height; ++y)
        {
            const auto* mask = bitmap + pitch * height + (height - y - 1) * mask_pitch;
            for (unsigned x = 0; x < width; ++x)
            {
                (*pixels)[(y * width + x) * 4 + 3] = (mask[x / 8] & (0x80 >> (x % 8))) ? 0 : 255;
            }
        }
    }
    return ImageFrame::Create(width, height, width * 4, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
} // namespace

std::optional<ImageFrame> DecodeIcon(const unsigned char* data, std::size_t size)
{
    if (DetectRasterFormat(data, size) != RasterFormat::Icon)
    {
        return std::nullopt;
    }
    const auto count = Read16(data + 4);
    if (count > (size - 6) / 16)
    {
        return std::nullopt;
    }
    std::vector<Entry> entries;
    for (unsigned i = 0; i < count; ++i)
    {
        const auto* p = data + 6 + 16 * i;
        const auto offset = Read32(p + 12);
        const auto length = Read32(p + 8);
        if (offset >= 6 + 16 * count && offset <= size && length >= 8 && length <= size - offset)
        {
            entries.push_back({data + offset, length, p[0] ? p[0] : 256U, p[1] ? p[1] : 256U, Read16(p + 6)});
        }
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b)
    {
        const auto area = a.width * a.height;
        const auto other = b.width * b.height;
        return area == other ? a.depth > b.depth : area > other;
    });
    for (const auto& entry : entries)
    {
        if (!std::memcmp(entry.data, "\x89PNG\r\n\x1a\n", 8))
        {
            // Validate the embedded dimensions before libpng allocates a full frame.
            if (entry.size >= 24 && ReadBigEndian32(entry.data + 16) == entry.width &&
                ReadBigEndian32(entry.data + 20) == entry.height)
            {
                if (auto image = DecodePng(entry.data, entry.size))
                {
                    return image;
                }
            }
        }
        else if (auto image = DecodeDib(entry))
        {
            return image;
        }
    }
    return std::nullopt;
}
