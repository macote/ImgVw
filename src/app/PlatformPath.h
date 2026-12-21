#pragma once

#include <string>
#include <utility>

class PlatformPath final
{
  public:
#ifdef _WIN32
    using NativeString = std::wstring;
#else
    using NativeString = std::string;
#endif

    PlatformPath() = default;
    PlatformPath(NativeString path) : path_(std::move(path)) {}
    PlatformPath(const NativeString::value_type* path) : path_(path) {}

    static PlatformPath FromNative(NativeString path)
    {
        return PlatformPath(std::move(path));
    }

    const NativeString& ToNativeString() const &
    {
        return path_;
    }

    NativeString ToNativeString() &&
    {
        return std::move(path_);
    }

    bool Empty() const
    {
        return path_.empty();
    }

    PlatformPath Filename() const;
    PlatformPath Extension() const;
    PlatformPath Parent() const;
    std::string DisplayUtf8() const;

    bool operator==(const PlatformPath& other) const
    {
        return path_ == other.path_;
    }

    bool operator!=(const PlatformPath& other) const
    {
        return !(*this == other);
    }

    bool operator<(const PlatformPath& other) const;

  private:
    NativeString path_;
};
