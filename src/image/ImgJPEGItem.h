#pragma once

#include "ImgJPEGDecoder.h"
#include "ImgItem.h"
#include <windows.h>
#include <gdiplus.h>
#include <string>

class ImgJPEGItem final : public ImgItem
{
  public:
    ImgJPEGItem(std::wstring filepath, INT targetwidth, INT targetheight);
    ImgJPEGItem(const ImgJPEGItem&) = delete;
    ImgJPEGItem& operator=(const ImgJPEGItem&) = delete;
    void Load();

  private:
    static void UpdateDecodeProgress(int percent, void* context);
    void SetLoadError();

    std::string errorstring_;
};
