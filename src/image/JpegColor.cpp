#include "JpegColor.h"

#include "ColorProfile.h"

JpegTransform CreateJpegTransform(const void* data, std::size_t size, cmsColorSpaceSignature space)
{
    if (!data || !size || size > kMaxIccBytes)
    {
        return {};
    }
    auto source = ColorProfile::OpenFromMemory(data, static_cast<cmsUInt32Number>(size));
    if (!source.IsValid() || cmsGetColorSpace(source.get()) != space ||
        cmsGetDeviceClass(source.get()) == cmsSigLinkClass)
    {
        return {};
    }
    auto destination = ColorProfile::CreateSrgb();
    if (!destination.IsValid())
    {
        return {};
    }

    const auto format = space == cmsSigCmykData ? TYPE_CMYK_8_REV : space == cmsSigGrayData ? TYPE_GRAY_8 : TYPE_BGR_8;
    return JpegTransform(cmsCreateTransform(source.get(), format, destination.get(), TYPE_BGR_8, INTENT_PERCEPTUAL, 0));
}
