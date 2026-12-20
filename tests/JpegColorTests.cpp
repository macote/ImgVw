#include "ImageDecoder.h"
#include "LinuxCmykProfile.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <jpeglib.h>

namespace
{
using Bytes = ImageFrame::PixelBuffer;

struct ConfigDirectory
{
    std::filesystem::path root;

    ~ConfigDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

Bytes MakeJpeg(J_COLOR_SPACE space, const Bytes& profile, bool conventional = false)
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

Bytes LinearProfile(bool gray)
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

bool TestTransforms(const Bytes& cmyk)
{
    const auto rgb = LinearProfile(false);
    const auto gray = LinearProfile(true);
    for (const auto space : {JCS_RGB, JCS_GRAYSCALE})
    {
        const auto jpeg = MakeJpeg(space, space == JCS_RGB ? rgb : gray);
        const auto frame = DecodeImage(jpeg.data(), jpeg.size());
        if (!frame || std::abs(frame->pixels()->front() - 188) > 3)
        {
            return false;
        }
    }
    const auto mismatch = MakeJpeg(JCS_RGB, gray);
    if (DecodeImage(mismatch.data(), mismatch.size(), LoadCmykFallback))
    {
        return false;
    }

    const auto conventional = MakeJpeg(JCS_CMYK, {}, true);
    const auto normal = DecodeImage(conventional.data(), conventional.size(), LoadCmykFallback);
    if (!normal || normal->pixels()->front() < 220 || normal->pixels()->back() > 65)
    {
        return false;
    }

    for (const auto space : {JCS_CMYK, JCS_YCCK})
    {
        const auto plain = MakeJpeg(space, {});
        const auto tagged = MakeJpeg(space, cmyk);
        const auto invalid = MakeJpeg(space, rgb);
        const auto fallback = DecodeImage(plain.data(), plain.size(), LoadCmykFallback);
        const auto embedded = DecodeImage(tagged.data(), tagged.size());
        const auto recovered = DecodeImage(invalid.data(), invalid.size(), LoadCmykFallback);
        if (!fallback || !embedded || !recovered || *fallback->pixels() != *embedded->pixels() ||
            *fallback->pixels() != *recovered->pixels() || fallback->stride() != 3 ||
            fallback->pixels()->front() < 220 || fallback->pixels()->back() > 65)
        {
            return false;
        }
    }
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }
    g_autofree char* root = g_dir_make_tmp("imgvw-color-XXXXXX", nullptr);
    if (!root || !g_setenv("XDG_CONFIG_HOME", root, true) || root != std::string(g_get_user_config_dir()))
    {
        return 1;
    }
    ConfigDirectory config{root};
    std::ifstream input(argv[1], std::ios::binary);
    const Bytes cmyk(std::istreambuf_iterator<char>{input}, {});
    if (cmyk.empty() || !TestTransforms(cmyk))
    {
        std::cerr << "JPEG ICC conversion or fallback failed.\n";
        return 1;
    }

    const auto saved = config.root / "imgvw" / "default.icc";
    g_autoptr(GFile) source = g_file_new_for_path(argv[1]);
    g_autoptr(GError) error = nullptr;
    if (!SaveCmykProfile(source, &error) || std::filesystem::file_size(saved) != cmyk.size())
    {
        return 1;
    }
    const auto wrong = config.root / "rgb.icc";
    const auto rgb = LinearProfile(false);
    std::ofstream(wrong, std::ios::binary).write(reinterpret_cast<const char*>(rgb.data()), rgb.size());
    g_autoptr(GFile) invalid = g_file_new_for_path(wrong.c_str());
    if (SaveCmykProfile(invalid, &error) || !error || std::filesystem::file_size(saved) != cmyk.size())
    {
        return 1;
    }
    g_clear_error(&error);
    if (!ResetCmykProfile(&error) || std::filesystem::exists(saved) || !LoadCmykFallback())
    {
        return 1;
    }
    return 0;
}
