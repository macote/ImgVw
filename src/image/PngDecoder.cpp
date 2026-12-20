#include "PngDecoder.h"

#include "IccTransform.h"

#include <png.h>

#include <cstring>

namespace
{
constexpr std::size_t kMaxPixels = 64 * 1024 * 1024;
constexpr png_uint_32 kMaxDimension = 1000000;

struct PngReader
{
    png_structp png{};
    png_infop info{};
    png_const_bytep next{};
    std::size_t remaining{};

    PngReader() = default;
    PngReader(const PngReader&) = delete;
    PngReader& operator=(const PngReader&) = delete;

    ~PngReader()
    {
        png_destroy_read_struct(&png, &info, nullptr);
    }

    static void Read(png_structp png, png_bytep output, png_size_t count)
    {
        auto* input = static_cast<PngReader*>(png_get_io_ptr(png));
        if (count > input->remaining)
        {
            png_error(png, "Truncated PNG");
        }
        std::memcpy(output, input->next, count);
        input->next += count;
        input->remaining -= count;
    }

    // Keep ownership in the caller so libpng's longjmp never skips a C++ destructor.
    bool ReadHeader(const void* data, std::size_t size)
    {
        next = static_cast<png_const_bytep>(data);
        remaining = size;
        png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
        if (!png)
        {
            return false;
        }
        if (setjmp(png_jmpbuf(png)))
        {
            return false;
        }
        info = png_create_info_struct(png);
        if (!info)
        {
            return false;
        }
        png_set_read_fn(png, this, Read);
        png_set_user_limits(png, kMaxDimension, kMaxDimension);
        png_set_chunk_malloc_max(png, kMaxIccBytes);
        png_read_info(png, info);
        return true;
    }

    bool ReadPixels(png_bytepp rows, std::size_t stride)
    {
        if (setjmp(png_jmpbuf(png)))
        {
            return false;
        }
        const int type = png_get_color_type(png, info);
        const int depth = png_get_bit_depth(png, info);
        png_set_expand(png);
        if (depth == 16)
        {
            png_set_scale_16(png);
        }
        if (!(type & PNG_COLOR_MASK_COLOR))
        {
            png_set_gray_to_rgb(png);
        }
        if (!(type & PNG_COLOR_MASK_ALPHA) && !png_get_valid(png, info, PNG_INFO_tRNS))
        {
            png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
        }
        png_set_interlace_handling(png);
        png_read_update_info(png, info);
        if (png_get_bit_depth(png, info) != 8 || png_get_channels(png, info) != 4 ||
            png_get_rowbytes(png, info) != stride)
        {
            return false;
        }
        png_read_image(png, rows);
        png_read_end(png, nullptr);
        return true;
    }
};

bool ValidPoint(const cmsCIExyY& point)
{
    return point.x >= 0 && point.y > 0 && point.x + point.y <= 1.00001;
}

IccTransform GammaTransform(png_structp png, png_infop info)
{
    double gamma{};
    if (png_get_valid(png, info, PNG_INFO_sRGB) || !png_get_gAMA(png, info, &gamma) || gamma < 0.1 || gamma > 10)
    {
        return {};
    }

    cmsCIExyY white{0, 0, 1};
    cmsCIExyYTRIPLE primaries{{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    auto& red = primaries.Red;
    auto& green = primaries.Green;
    auto& blue = primaries.Blue;
    if (png_get_cHRM(png, info, &white.x, &white.y, &red.x, &red.y, &green.x, &green.y, &blue.x, &blue.y) &&
        ValidPoint(white) && ValidPoint(red) && ValidPoint(green) && ValidPoint(blue))
    {
        auto transform = CreateRgbGammaTransform(1.0 / gamma, white, primaries);
        if (transform)
        {
            return transform;
        }
    }

    // gAMA encodes the inverse of the decoding exponent. Assume D65 and sRGB primaries without usable cHRM.
    constexpr cmsCIExyY kD65{0.3127, 0.3290, 1};
    constexpr cmsCIExyYTRIPLE kSrgbPrimaries{{0.64, 0.33, 1}, {0.30, 0.60, 1}, {0.15, 0.06, 1}};
    return CreateRgbGammaTransform(1.0 / gamma, kD65, kSrgbPrimaries);
}

IccTransform PngTransform(png_structp png, png_infop info)
{
    png_charp name{};
    int compression{};
    png_bytep profile{};
    png_uint_32 size{};
    if (png_get_iCCP(png, info, &name, &compression, &profile, &size))
    {
        const bool gray = !(png_get_color_type(png, info) & PNG_COLOR_MASK_COLOR);
        auto transform = CreateSrgbTransform(profile, size, gray ? TYPE_GRAY_8 : TYPE_RGBA_8);
        if (transform)
        {
            return transform;
        }
    }
    return GammaTransform(png, info);
}

void ConvertToSrgb(const IccTransform& transform, ImageFrame::PixelBuffer& pixels)
{
    if (cmsGetTransformInputFormat(transform.get()) == TYPE_GRAY_8)
    {
        // Only 256 gray codes remain after normalization. Convert once and leave each pixel's alpha untouched.
        std::uint8_t codes[256];
        std::uint8_t bgr[256][3];
        for (int i = 0; i < 256; ++i)
        {
            codes[i] = static_cast<std::uint8_t>(i);
        }
        cmsDoTransform(transform.get(), codes, bgr, 256);
        for (std::size_t i = 0; i < pixels.size(); i += 4)
        {
            const auto* color = bgr[pixels[i]];
            pixels[i] = color[2];
            pixels[i + 1] = color[1];
            pixels[i + 2] = color[0];
        }
    }
    else
    {
        cmsDoTransform(transform.get(), pixels.data(), pixels.data(), static_cast<cmsUInt32Number>(pixels.size() / 4));
    }
}
} // namespace

std::optional<ImageFrame> DecodePng(const void* data, std::size_t size)
{
    if (!data || size < 8 || png_sig_cmp(static_cast<png_const_bytep>(data), 0, 8))
    {
        return std::nullopt;
    }
    PngReader reader;
    if (!reader.ReadHeader(data, size))
    {
        return std::nullopt;
    }
    const auto width = png_get_image_width(reader.png, reader.info);
    const auto height = png_get_image_height(reader.png, reader.info);
    if (!height || !width || width > kMaxPixels / height)
    {
        return std::nullopt;
    }

    // Read metadata before png_read_update_info replaces the original color type with RGBA.
    const auto transform = PngTransform(reader.png, reader.info);
    const std::size_t stride = width * 4;
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    std::vector<png_bytep> rows(height);
    for (std::size_t y = 0; y < height; ++y)
    {
        rows[y] = pixels->data() + y * stride;
    }
    if (!reader.ReadPixels(rows.data(), stride))
    {
        return std::nullopt;
    }
    if (transform)
    {
        ConvertToSrgb(transform, *pixels);
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
