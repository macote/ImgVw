#include "TiffDecoder.h"

#include "ExifOrientation.h"
#include "IccTransform.h"
#include "RgbaFrame.h"

#include <tiffio.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace
{
struct Input
{
    const unsigned char* data;
    std::size_t size;
    std::size_t offset{};
};

tmsize_t Read(thandle_t handle, void* dest, tmsize_t length)
{
    auto& input = *static_cast<Input*>(handle);
    if (length <= 0)
    {
        return 0;
    }
    const auto count = std::min(static_cast<std::size_t>(length), input.size - input.offset);
    std::memcpy(dest, input.data + input.offset, count);
    input.offset += count;
    return static_cast<tmsize_t>(count);
}

toff_t Seek(thandle_t handle, toff_t offset, int origin)
{
    auto& input = *static_cast<Input*>(handle);
    if (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END)
    {
        return static_cast<toff_t>(-1);
    }
    const auto base = origin == SEEK_CUR ? input.offset : origin == SEEK_END ? input.size : 0;
    // libtiff passes negative relative offsets using unsigned toff_t.
    const auto position = base + offset;
    if (position > input.size)
    {
        return static_cast<toff_t>(-1);
    }
    input.offset = static_cast<std::size_t>(position);
    return position;
}
} // namespace

std::optional<ImageFrame> DecodeTiff(const unsigned char* data, std::size_t size)
{
    Input input{data, size};
    std::unique_ptr<TIFFOpenOptions, decltype(&TIFFOpenOptionsFree)> options(TIFFOpenOptionsAlloc(),
                                                                            TIFFOpenOptionsFree);
    if (!data || !size || !options)
    {
        return std::nullopt;
    }
    TIFFOpenOptionsSetMaxSingleMemAlloc(options.get(), 256 * 1024 * 1024);
    const auto write = [](thandle_t, void*, tmsize_t) -> tmsize_t { return 0; };
    const auto close = [](thandle_t) { return 0; };
    const auto length = [](thandle_t h) -> toff_t { return static_cast<Input*>(h)->size; };
    std::unique_ptr<TIFF, decltype(&TIFFClose)> file(
        TIFFClientOpenExt("image", "rm", &input, Read, write, Seek, close, length, nullptr, nullptr, options.get()),
        TIFFClose);

    // Open only the first directory. libtiff handles classic TIFF and BigTIFF in either byte order.
    std::uint32_t width{}, height{};
    if (!file || !TIFFGetField(file.get(), TIFFTAG_IMAGEWIDTH, &width) ||
        !TIFFGetField(file.get(), TIFFTAG_IMAGELENGTH, &height) || !width || !height ||
        width > (64U * 1024 * 1024) / height)
    {
        return std::nullopt;
    }
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFFGetFieldDefaulted(file.get(), TIFFTAG_ORIENTATION, &orientation);
    std::vector<std::uint32_t> raster(static_cast<std::size_t>(width) * height);
    // Request storage order. libtiff's built-in flips alone cannot transpose orientations 5 through 8.
    if (!TIFFReadRGBAImageOriented(file.get(), width, height, raster.data(), orientation, 1))
    {
        return std::nullopt;
    }
    const exif::PixelMapping mapping(orientation, width, height);
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(raster.size() * 4);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto sample = raster[y * width + x];
            auto* dest = pixels->data() + mapping.Index(x, y) * 4;
            dest[0] = TIFFGetR(sample);
            dest[1] = TIFFGetG(sample);
            dest[2] = TIFFGetB(sample);
            dest[3] = TIFFGetA(sample);
        }
    }
    UnpremultiplyRgba8(pixels->data(), raster.size());
    std::uint32_t profile_size{};
    void* profile{};
    if (TIFFGetField(file.get(), TIFFTAG_ICCPROFILE, &profile_size, &profile))
    {
        if (auto transform = CreateSrgbTransform(profile, profile_size, TYPE_RGBA_8))
        {
            cmsDoTransform(transform.get(), pixels->data(), pixels->data(), width * height);
        }
    }
    return ImageFrame::Create(mapping.width(), mapping.height(), mapping.width() * 4, PixelFormat::Rgba8,
                              RowOrder::TopDown, pixels);
}
