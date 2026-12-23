#pragma once

#include "ImageSignature.h"
#include "ImgItem.h"
#include <windows.h>
#include <cstddef>

class ImgFormatDetector
{
  public:
    static DetectedImageFormat Detect(const BYTE* bytes, std::size_t byte_count);
    static ImgItem::Format ToImgItemFormat(DetectedImageFormat format);
};
