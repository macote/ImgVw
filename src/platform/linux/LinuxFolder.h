#pragma once

#include "ImgFileList.h"

#include <gio/gio.h>
#include <map>

class LinuxFolder final
{
  public:
    bool Scan(const char* path, GCancellable* cancel, GError** error);
    const std::string& CurrentPath() const;
    ImgFileList files;

  private:
    void Add(const char* name, const char* path, bool select);

    std::map<std::wstring, std::string> paths_;
};
