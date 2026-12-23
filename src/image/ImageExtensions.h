#pragma once

#include <string_view>

enum class ImageFamily
{
    Unsupported,
    JPEG,
    PNG,
    HEIF,
    Other
};

struct ImageExtension
{
    std::string_view suffix;
    ImageFamily family;
};

inline constexpr ImageExtension kImageExtensions[] = {
    {".jpg", ImageFamily::JPEG},   {".jpeg", ImageFamily::JPEG}, {".jpe", ImageFamily::JPEG},
    {".png", ImageFamily::PNG},    {".heic", ImageFamily::HEIF}, {".heif", ImageFamily::HEIF},
    {".hif", ImageFamily::HEIF},   {".bmp", ImageFamily::Other}, {".gif", ImageFamily::Other},
    {".ico", ImageFamily::Other},  {".tif", ImageFamily::Other}, {".tiff", ImageFamily::Other},
};

template <typename Char>
ImageFamily ImageFamilyForName(std::basic_string_view<Char> name)
{
    const auto dot = name.rfind('.');
    if (dot == name.npos)
    {
        return ImageFamily::Unsupported;
    }
    const auto extension = name.substr(dot);
    for (const auto& entry : kImageExtensions)
    {
        if (entry.suffix.size() != extension.size())
        {
            continue;
        }
        std::size_t i = 0;
        for (; i < extension.size(); ++i)
        {
            const auto ch = extension[i];
            const auto lower = ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
            if (lower != entry.suffix[i])
            {
                break;
            }
        }
        if (i == extension.size())
        {
            return entry.family;
        }
    }
    return ImageFamily::Unsupported;
}
