#include "ImageDecoder.h"
#include "CmykProfile.h"
#include "support/JpegSamples.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace
{
using jpeg_samples::Bytes;
using jpeg_samples::LinearProfile;
using jpeg_samples::MakeJpeg;

struct ConfigDirectory
{
    std::filesystem::path root;

    ~ConfigDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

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
    const auto custom = config.root / "custom.ICM";
    const auto black = jpeg_samples::BlackCmykProfile();
    std::ofstream(custom, std::ios::binary).write(reinterpret_cast<const char*>(black.data()), black.size());
    g_autoptr(GFile) selected = g_file_new_for_path(custom.c_str());
    g_autofree char* uri = g_file_get_uri(selected);
    LinuxColorProfiles store;
    const auto plain = MakeJpeg(JCS_CMYK, {});
    const auto tagged = MakeJpeg(JCS_CMYK, cmyk);
    const auto first_pixel = [](const Bytes& jpeg) {
        auto frame = DecodeImage(jpeg.data(), jpeg.size(), LoadCmykFallback);
        return frame ? static_cast<int>(frame->pixels()->front()) : -1;
    };
    if (!store.Save(uri) || !std::filesystem::remove(custom) || first_pixel(plain) < 0 || first_pixel(plain) > 5 ||
        first_pixel(tagged) < 220)
    {
        std::cerr << "Custom ICM fallback or embedded profile precedence failed.\n";
        return 1;
    }
    const auto wrong = config.root / "rgb.icc";
    const auto rgb = LinearProfile(false);
    std::ofstream(wrong, std::ios::binary).write(reinterpret_cast<const char*>(rgb.data()), rgb.size());
    g_autoptr(GFile) invalid = g_file_new_for_path(wrong.c_str());
    if (SaveCmykProfile(invalid, &error) || !error || first_pixel(plain) > 5 || first_pixel(plain) < 0)
    {
        return 1;
    }
    g_clear_error(&error);
    std::ofstream(wrong, std::ios::binary) << "broken";
    if (SaveCmykProfile(invalid, &error) || !error)
    {
        return 1;
    }
    g_clear_error(&error);
    std::filesystem::resize_file(wrong, kMaxIccBytes + 1);
    if (SaveCmykProfile(invalid, &error) || !error || std::filesystem::file_size(saved) != black.size())
    {
        return 1;
    }
    g_clear_error(&error);
    std::ofstream(saved, std::ios::binary) << "broken";
    if (first_pixel(plain) < 220 || !store.Reset() || !store.Reset() || std::filesystem::exists(saved) ||
        first_pixel(plain) < 220)
    {
        std::cerr << "Damaged override or reset did not restore bundled colors.\n";
        return 1;
    }
    std::filesystem::create_directory(saved);
    if (store.Reset() || SaveCmykProfile(source, &error) || !error || !std::filesystem::is_directory(saved))
    {
        return 1;
    }
    return 0;
}
