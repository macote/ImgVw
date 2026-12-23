#pragma once

#include "ImgItem.h"

class ImgPNGItem final : public ImgItem
{
  public:
    using ImgItem::ImgItem;
    void Load() override;
};
