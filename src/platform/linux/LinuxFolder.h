#pragma once

#include "ImgFileList.h"

#include <gio/gio.h>
#include <vector>

class LinuxFolder final
{
  public:
    bool Scan(const char* path, GCancellable* cancel, GError** error, bool recursive = false);
    bool Forget(const std::string& path);
    bool Select(const std::string& path);
    std::string CurrentPath() const;
    std::vector<std::string> PreloadPaths() const;
    ImgFileList files;

  private:
    void Add(const char* path, bool select);
};
