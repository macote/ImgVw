#pragma once

#include "ImageFrame.h"

#include <lcms2.h>
#include <png.h>

namespace png_samples
{
using Bytes = ImageFrame::PixelBuffer;

enum class Metadata
{
    None,
    Srgb,
    Gamma,
    DisplayP3,
    Icc,
    BrokenIcc
};

inline Bytes LinearProfile(bool gray)
{
    auto* curve = cmsBuildGamma(nullptr, 1.0);
    cmsToneCurve* curves[] = {curve, curve, curve};
    const cmsCIExyY white{0.3127, 0.3290, 1};
    const cmsCIExyYTRIPLE primaries{{0.64, 0.33, 1}, {0.30, 0.60, 1}, {0.15, 0.06, 1}};
    auto profile = gray ? cmsCreateGrayProfile(cmsD50_xyY(), curve) : cmsCreateRGBProfile(&white, &primaries, curves);
    cmsFreeToneCurve(curve);
    cmsUInt32Number size{};
    cmsSaveProfileToMem(profile, nullptr, &size);
    Bytes data(size);
    cmsSaveProfileToMem(profile, data.data(), &size);
    cmsCloseProfile(profile);
    return data;
}

inline void Write(png_structp png, png_bytep data, png_size_t size)
{
    auto& output = *static_cast<Bytes*>(png_get_io_ptr(png));
    output.insert(output.end(), data, data + size);
}

inline Bytes MakePng(Metadata metadata, int type, int depth, int interlace)
{
    Bytes output;
    const auto profile = metadata == Metadata::Icc ? LinearProfile(type == PNG_COLOR_TYPE_GRAY_ALPHA) : Bytes{};
    auto* png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    auto* info = png_create_info_struct(png);
    png_set_write_fn(png, &output, Write, nullptr);
    png_set_IHDR(png, info, 1, 1, depth, type, interlace, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

    if (metadata == Metadata::Icc)
    {
        // Deliberately different gamma to catch double conversion.
        png_set_gAMA(png, info, 0.45455);
        png_set_iCCP(png, info, "Linear", 0, profile.data(), static_cast<png_uint_32>(profile.size()));
    }
    else if (metadata == Metadata::Srgb)
    {
        png_set_sRGB_gAMA_and_cHRM(png, info, PNG_sRGB_INTENT_PERCEPTUAL);
    }
    else if (metadata != Metadata::None)
    {
        png_set_gAMA(png, info, 1.0);
        if (metadata == Metadata::DisplayP3)
        {
            png_set_cHRM(png, info, 0.3127, 0.3290, 0.68, 0.32, 0.265, 0.69, 0.15, 0.06);
        }
    }

    png_byte rgba[] = {128, 64, 32, 77};
    png_byte gray[] = {128, 77};
    png_byte rgba16[] = {128, 128, 64, 64, 32, 32, 77, 77};
    png_byte index = 0;
    png_bytep row = rgba;
    if (type == PNG_COLOR_TYPE_PALETTE)
    {
        png_color color{128, 64, 32};
        png_set_PLTE(png, info, &color, 1);
        png_set_tRNS(png, info, &rgba[3], 1, nullptr);
        row = &index;
    }
    else if (type == PNG_COLOR_TYPE_GRAY_ALPHA)
    {
        row = gray;
    }
    else if (depth == 16)
    {
        row = rgba16;
    }
    png_write_info(png, info);
    if (metadata == Metadata::BrokenIcc)
    {
        const png_byte broken[] = {'B', 'a', 'd', 0, 0, 1, 2, 3};
        png_write_chunk(png, reinterpret_cast<png_const_bytep>("iCCP"), broken, sizeof(broken));
    }
    png_write_image(png, &row);
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    return output;
}

inline Bytes InterlacedPalette()
{
    Bytes output;
    auto* png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    auto* info = png_create_info_struct(png);
    png_set_write_fn(png, &output, Write, nullptr);
    png_set_IHDR(png, info, 9, 9, 1, PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_ADAM7, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_color colors[] = {{255, 0, 0}, {0, 0, 255}};
    png_byte alpha[] = {255, 0};
    png_set_PLTE(png, info, colors, 2);
    png_set_tRNS(png, info, alpha, 2, nullptr);
    png_write_info(png, info);
    // A diagonal in a packed 1-bit image exercises all seven passes and the partial last byte.
    png_byte data[9][2]{};
    png_bytep rows[9]{};
    for (int y = 0; y < 9; ++y)
    {
        data[y][y / 8] = static_cast<png_byte>(128 >> (y % 8));
        rows[y] = data[y];
    }
    png_write_image(png, rows);
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    return output;
}

inline Bytes TransparentEdge()
{
    // Blue is fully transparent and must not tint the red pixel when downscaled.
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = 2;
    image.height = 1;
    image.format = PNG_FORMAT_RGBA;
    const png_byte pixels[] = {255, 0, 0, 255, 0, 0, 255, 0};
    Bytes encoded(1024);
    png_alloc_size_t size = encoded.size();
    if (!png_image_write_to_memory(&image, encoded.data(), &size, 0, pixels, 0, nullptr))
    {
        return {};
    }
    encoded.resize(size);
    return encoded;
}
} // namespace png_samples
