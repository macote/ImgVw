#pragma once

#include <gio/gio.h>
#include <string>
#include <sys/stat.h>

enum class RemovalMode
{
    Trash,
    Permanent
};

// Capture the directory entry during loading. A symlink is removed as a link, never through its target.
class ImageFile final
{
  public:
    explicit ImageFile(const std::string& path) : path_(path) {}

    const std::string& path() const
    {
        return path_;
    }

    bool Capture();
    bool Remove(RemovalMode mode, GError** error) const;

  private:
    std::string path_;
    struct stat entry_{};
};
