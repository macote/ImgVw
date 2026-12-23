#pragma once

#include "ImgFileList.h"

#include <gio/gio.h>
#include <functional>
#include <vector>

class Folder final
{
  public:
    using Found = std::function<void(PlatformPath)>;
    bool Scan(const char* path, GCancellable* cancel, GError** error, bool recursive = false,
              const Found& found = {});
    bool ScanSubfolders(std::vector<PlatformPath> pending, GCancellable* cancel, GError** error, const Found& found);
    bool Forget(const std::string& path);
    bool Select(const std::string& path);
    std::string CurrentPath() const;
    std::vector<std::string> PreloadPaths() const;
    ImgFileList files;
    std::vector<PlatformPath> subfolders;
    bool incomplete{};

  private:
    bool Walk(std::vector<PlatformPath> pending, bool explicit_root, bool recursive, GCancellable* cancel,
              GError** error, const Found& found);
};
