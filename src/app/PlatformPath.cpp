#include "PlatformPath.h"

#include <cwctype>
#include <string_view>

namespace
{
using View = std::basic_string_view<PlatformPath::NativeString::value_type>;

std::size_t FilenameOffset(View path)
{
#ifdef _WIN32
    return path.find_last_of(L"\\/") + 1;
#else
    return path.rfind('/') + 1;
#endif
}

// Decode only for presentation and ordering. Invalid units never change the stored identity.
constexpr unsigned kInvalid = 0x110000;

unsigned NextCharacter(View& text)
{
#ifdef _WIN32
    const unsigned first = text.front();
    text.remove_prefix(1);
    if (first < 0xd800 || first > 0xdfff)
    {
        return first;
    }
    if (first >= 0xdc00 || text.empty() || text.front() < 0xdc00 || text.front() > 0xdfff)
    {
        return kInvalid;
    }
    const unsigned second = text.front();
    text.remove_prefix(1);
    return 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
#else
    const auto first = static_cast<unsigned char>(text.front());
    text.remove_prefix(1);
    if (first < 0x80)
    {
        return first;
    }
    if (first < 0xc2 || first > 0xf4)
    {
        return kInvalid;
    }
    const unsigned count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
    unsigned value = first & (0x3f >> count);
    for (unsigned i = 0; i < count; ++i)
    {
        if (i >= text.size() || (text[i] & 0xc0) != 0x80)
        {
            return kInvalid;
        }
        value = (value << 6) | (text[i] & 0x3f);
    }
    if ((count == 2 && value < 0x800) || (count == 3 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
    {
        return kInvalid;
    }
    text.remove_prefix(count);
    return value;
#endif
}

unsigned FoldNext(View& text)
{
#ifdef _WIN32
    const auto unit = text.front();
    text.remove_prefix(1);
    return std::towlower(unit);
#else
    const auto value = NextCharacter(text);
    return value == kInvalid ? kInvalid : std::towlower(value);
#endif
}

int ComparePart(View left, View right)
{
    auto a = left;
    auto b = right;
    while (!a.empty() && !b.empty())
    {
        const auto x = FoldNext(a);
        const auto y = FoldNext(b);
        if (x != y)
        {
            return x < y ? -1 : 1;
        }
    }
    if (a.empty() != b.empty())
    {
        return a.empty() ? -1 : 1;
    }
    return left.compare(right);
}
} // namespace

bool PlatformPath::operator<(const PlatformPath& other) const
{
    const View a = path_;
    const View b = other.path_;
    const auto i = FilenameOffset(a);
    const auto j = FilenameOffset(b);
    const int folders = ComparePart(a.substr(0, i), b.substr(0, j));
    return folders ? folders < 0 : ComparePart(a.substr(i), b.substr(j)) < 0;
}

PlatformPath PlatformPath::Filename() const
{
    return path_.substr(FilenameOffset(path_));
}

PlatformPath PlatformPath::Extension() const
{
    const auto dot = path_.rfind('.');
    if (dot == NativeString::npos || dot <= FilenameOffset(path_) ||
        (dot == FilenameOffset(path_) + 1 && path_[dot - 1] == '.' && dot + 1 == path_.size()))
    {
        return {};
    }
    return path_.substr(dot);
}

PlatformPath PlatformPath::Parent() const
{
    const auto offset = FilenameOffset(path_);
    if (offset <= 1)
    {
        return path_.substr(0, offset);
    }
#ifdef _WIN32
    if (offset == 3 && path_[1] == ':')
    {
        return path_.substr(0, offset);
    }
#endif
    return path_.substr(0, offset - 1);
}

std::string PlatformPath::DisplayUtf8() const
{
    std::string result;
    View text = path_;
    while (!text.empty())
    {
        const auto value = NextCharacter(text);
        if (value == kInvalid)
        {
            result += "\xef\xbf\xbd";
        }
        else if (value < 0x80)
        {
            result += static_cast<char>(value);
        }
        else
        {
            const unsigned count = value < 0x800 ? 1 : value < 0x10000 ? 2 : 3;
            const unsigned prefix = count == 1 ? 0xc0 : count == 2 ? 0xe0 : 0xf0;
            result += static_cast<char>(prefix | (value >> (6 * count)));
            for (unsigned i = count; i > 0; --i)
            {
                result += static_cast<char>(0x80 | ((value >> (6 * (i - 1))) & 0x3f));
            }
        }
    }
    return result;
}
