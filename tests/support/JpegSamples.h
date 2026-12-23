#pragma once

#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>
#include <jpeglib.h>
#include <lcms2.h>

namespace jpeg_samples
{
using Bytes = std::vector<unsigned char>;

inline constexpr const char* kOrder[] = {"012345", "210543", "543210", "345012", "031425", "304152", "524130", "251403"};

inline Bytes Oriented(unsigned char orientation, bool progressive, int width = 3, int height = 2)
{
    jpeg_compress_struct encoder{};
    jpeg_error_mgr errors{};
    encoder.err = jpeg_std_error(&errors);
    jpeg_create_compress(&encoder);
    unsigned char* data = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&encoder, &data, &size);
    encoder.image_width = width;
    encoder.image_height = height;
    encoder.input_components = 1;
    encoder.in_color_space = JCS_GRAYSCALE;
    jpeg_set_defaults(&encoder);
    jpeg_set_quality(&encoder, 100, TRUE);
    if (progressive)
    {
        jpeg_simple_progression(&encoder);
    }
    jpeg_start_compress(&encoder, TRUE);
    const unsigned char exif[] = {'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0,
                                  0x12, 1, 3, 0, 1, 0, 0, 0, orientation, 0, 0, 0, 0, 0, 0, 0};
    jpeg_write_marker(&encoder, JPEG_APP0 + 1, exif, sizeof(exif));
    Bytes samples(width);
    JSAMPROW row = samples.data();
    while (encoder.next_scanline < encoder.image_height)
    {
        for (int x = 0; x < width; ++x)
        {
            samples[x] = static_cast<unsigned char>(20 + 40 * ((encoder.next_scanline * width + x) % 6));
        }
        jpeg_write_scanlines(&encoder, &row, 1);
    }
    jpeg_finish_compress(&encoder);
    Bytes result(data, data + size);
    jpeg_destroy_compress(&encoder);
    std::free(data);
    return result;
}

inline Bytes MakeJpeg(J_COLOR_SPACE space, const Bytes& profile, bool conventional = false)
{
    jpeg_compress_struct encoder{};
    jpeg_error_mgr errors{};
    encoder.err = jpeg_std_error(&errors);
    jpeg_create_compress(&encoder);
    unsigned char* data = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&encoder, &data, &size);
    encoder.image_width = 1;
    encoder.image_height = 2;
    encoder.input_components = space == JCS_GRAYSCALE ? 1 : space == JCS_RGB ? 3 : 4;
    encoder.in_color_space = space == JCS_YCCK ? JCS_CMYK : space;
    jpeg_set_defaults(&encoder);
    if (space == JCS_YCCK)
    {
        jpeg_set_colorspace(&encoder, JCS_YCCK);
    }
    if (conventional)
    {
        encoder.write_Adobe_marker = FALSE;
    }
    jpeg_set_quality(&encoder, 100, TRUE);
    jpeg_start_compress(&encoder, TRUE);
    if (!profile.empty())
    {
        jpeg_write_icc_profile(&encoder, profile.data(), static_cast<unsigned int>(profile.size()));
    }

    // Adobe CMYK samples are inverted. Use paper white above black.
    unsigned char top[] = {255, 255, 255, 255};
    unsigned char bottom[] = {0, 0, 0, 0};
    unsigned char mid[] = {128, 128, 128};
    JSAMPROW rows[] = {top, bottom};
    if (conventional)
    {
        std::swap(rows[0], rows[1]);
    }
    if (encoder.input_components != 4)
    {
        rows[0] = rows[1] = mid;
    }
    jpeg_write_scanlines(&encoder, rows, 2);
    jpeg_finish_compress(&encoder);
    Bytes result(data, data + size);
    jpeg_destroy_compress(&encoder);
    std::free(data);
    return result;
}

// A constant black Lab table makes fallback selection observable even for white CMYK input.
inline Bytes BlackCmykProfile()
{
    auto profile = cmsCreateProfilePlaceholder(nullptr);
    cmsSetProfileVersion(profile, 2.1);
    cmsSetDeviceClass(profile, cmsSigInputClass);
    cmsSetColorSpace(profile, cmsSigCmykData);
    cmsSetPCS(profile, cmsSigLabData);
    cmsWriteTag(profile, cmsSigMediaWhitePointTag, cmsD50_XYZ());
    cmsUInt16Number table[16 * 3]{};
    for (int i = 0; i < 16; ++i)
    {
        table[3 * i + 1] = table[3 * i + 2] = 0x8000;
    }
    auto* pipeline = cmsPipelineAlloc(nullptr, 4, 3);
    cmsPipelineInsertStage(pipeline, cmsAT_END, cmsStageAllocCLut16bit(nullptr, 2, 4, 3, table));
    cmsWriteTag(profile, cmsSigAToB0Tag, pipeline);
    cmsPipelineFree(pipeline);
    cmsUInt32Number size{};
    cmsSaveProfileToMem(profile, nullptr, &size);
    Bytes bytes(size);
    cmsSaveProfileToMem(profile, bytes.data(), &size);
    cmsCloseProfile(profile);
    return bytes;
}

inline Bytes LinearProfile(bool gray)
{
    auto* curve = cmsBuildGamma(nullptr, 1.0);
    cmsToneCurve* curves[] = {curve, curve, curve};
    cmsCIExyYTRIPLE primaries{{0.64, 0.33, 1}, {0.30, 0.60, 1}, {0.15, 0.06, 1}};
    auto profile = gray ? cmsCreateGrayProfile(cmsD50_xyY(), curve)
                        : cmsCreateRGBProfile(cmsD50_xyY(), &primaries, curves);
    cmsFreeToneCurve(curve);
    cmsUInt32Number size{};
    cmsSaveProfileToMem(profile, nullptr, &size);
    Bytes bytes(size);
    cmsSaveProfileToMem(profile, bytes.data(), &size);
    cmsCloseProfile(profile);
    return bytes;
}
} // namespace jpeg_samples
