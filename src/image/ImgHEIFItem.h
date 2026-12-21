#pragma once

#include "ImgItem.h"

#include <windows.h>
#include <string>

class ImgHEIFItem final : public ImgItem
{
  public:
    ImgHEIFItem(std::wstring filepath, INT targetwidth, INT targetheight);
    ImgHEIFItem(const ImgHEIFItem&) = delete;
    ImgHEIFItem& operator=(const ImgHEIFItem&) = delete;
    void Load() override;
};
