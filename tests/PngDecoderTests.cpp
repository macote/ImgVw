#include "PngDecoder.h"

#include <lcms2.h>
#include <png.h>

#include <cstdlib>
#include <iostream>

namespace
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

Bytes LinearProfile(bool gray)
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

void Write(png_structp png, png_bytep data, png_size_t size)
{
    auto& output = *static_cast<Bytes*>(png_get_io_ptr(png));
    output.insert(output.end(), data, data + size);
}

Bytes MakePng(Metadata metadata, int type, int depth, int interlace)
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
    png_byte rgb16[] = {128, 128, 64, 64, 32, 32};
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
        row = rgb16;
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

bool Check(Metadata metadata, const Bytes& expected, int type = PNG_COLOR_TYPE_RGBA, int depth = 8,
           int interlace = PNG_INTERLACE_NONE)
{
    const auto data = MakePng(metadata, type, depth, interlace);
    const auto frame = DecodePng(data.data(), data.size());
    if (!frame || frame->pixels()->size() != 4)
    {
        std::cerr << "PNG decode failed for metadata " << static_cast<int>(metadata) << " and type " << type << '\n';
        return false;
    }
    for (std::size_t i = 0; i < 4; ++i)
    {
        if (std::abs((*frame->pixels())[i] - expected[i]) > (i == 3 ? 0 : 1))
        {
            std::cerr << "Unexpected channel " << i << " for metadata " << static_cast<int>(metadata)
                      << " and type " << type << ": " << int((*frame->pixels())[i]) << '\n';
            return false;
        }
    }
    return true;
}
} // namespace

int main()
{
    const Bytes linear{188, 137, 99, 77};
    if (!Check(Metadata::None, {128, 64, 32, 77}) || !Check(Metadata::Srgb, {128, 64, 32, 77}) ||
        !Check(Metadata::Gamma, linear) || !Check(Metadata::DisplayP3, {197, 135, 93, 77}) ||
        !Check(Metadata::BrokenIcc, linear) || !Check(Metadata::Icc, linear) ||
        !Check(Metadata::Icc, {188, 188, 188, 77}, PNG_COLOR_TYPE_GRAY_ALPHA) ||
        !Check(Metadata::Icc, {188, 137, 99, 255}, PNG_COLOR_TYPE_RGB, 16) ||
        !Check(Metadata::Icc, linear, PNG_COLOR_TYPE_PALETTE, 8, PNG_INTERLACE_ADAM7))
    {
        return 1;
    }

    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = 1;
    image.height = 2;
    image.format = PNG_FORMAT_RGBA;
    const ImageFrame::PixelBuffer pixels{255, 0, 0, 255, 0, 0, 255, 128};
    unsigned char encoded[1024]{};
    png_alloc_size_t size = sizeof(encoded);
    if (!png_image_write_to_memory(&image, encoded, &size, 0, pixels.data(), 0, nullptr))
    {
        return 1;
    }

    const auto frame = DecodePng(encoded, size);
    if (!frame || frame->width() != 1 || frame->height() != 2 || frame->stride() != 4 ||
        frame->format() != PixelFormat::Rgba8 || frame->row_order() != RowOrder::TopDown || *frame->pixels() != pixels)
    {
        return 1;
    }
    return DecodePng(nullptr, 0) || DecodePng(encoded, size / 2) || DecodePng(pixels.data(), pixels.size());
}
