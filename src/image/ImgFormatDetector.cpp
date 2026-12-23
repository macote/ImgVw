#include "ImgFormatDetector.h"

DetectedImageFormat ImgFormatDetector::Detect(const BYTE* bytes, std::size_t byte_count)
{
    return DetectImageFormat(bytes, byte_count);
}

ImgItem::Format ImgFormatDetector::ToImgItemFormat(DetectedImageFormat format)
{
    switch (format)
    {
    case DetectedImageFormat::JPEG:
        return ImgItem::Format::JPEG;
    case DetectedImageFormat::PNG:
        return ImgItem::Format::PNG;
    case DetectedImageFormat::HEIF:
        return ImgItem::Format::HEIF;
    case DetectedImageFormat::GIF:
    case DetectedImageFormat::BMP:
    case DetectedImageFormat::TIFF:
    case DetectedImageFormat::ICO:
        return ImgItem::Format::Other;
    default:
        return ImgItem::Format::Unsupported;
    }
}
