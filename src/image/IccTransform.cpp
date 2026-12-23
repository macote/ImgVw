#include "IccTransform.h"

#include "ColorProfile.h"

namespace
{
IccTransform MakeTransform(cmsHPROFILE source, cmsUInt32Number input_format)
{
    auto destination = ColorProfile::CreateSrgb();
    if (!destination.IsValid())
    {
        return {};
    }

    const bool rgba = input_format == TYPE_RGBA_8;
    const auto output_format = rgba ? TYPE_RGBA_8 : TYPE_BGR_8;
    return IccTransform(cmsCreateTransform(source, input_format, destination.get(), output_format,
                                           INTENT_PERCEPTUAL, rgba ? cmsFLAGS_COPY_ALPHA : 0));
}
} // namespace

IccTransform CreateSrgbTransform(const void* data, std::size_t size, cmsUInt32Number input_format)
{
    if (!data || !size || size > kMaxIccBytes)
    {
        return {};
    }
    auto source = ColorProfile::OpenFromMemory(data, static_cast<cmsUInt32Number>(size));
    return CreateSrgbTransform(source.get(), input_format);
}

IccTransform CreateSrgbTransform(cmsHPROFILE source, cmsUInt32Number input_format)
{
    cmsColorSpaceSignature space;
    switch (input_format)
    {
    case TYPE_CMYK_8_REV:
        space = cmsSigCmykData;
        break;
    case TYPE_GRAY_8:
        space = cmsSigGrayData;
        break;
    case TYPE_BGR_8:
    case TYPE_RGBA_8:
        space = cmsSigRgbData;
        break;
    default:
        return {};
    }

    if (!source || cmsGetColorSpace(source) != space || cmsGetDeviceClass(source) == cmsSigLinkClass)
    {
        return {};
    }
    return MakeTransform(source, input_format);
}

IccTransform CreateRgbGammaTransform(double gamma, const cmsCIExyY& white, const cmsCIExyYTRIPLE& primaries)
{
    auto* curve = cmsBuildGamma(nullptr, gamma);
    if (!curve)
    {
        return {};
    }
    cmsToneCurve* curves[] = {curve, curve, curve};
    auto source = cmsCreateRGBProfile(&white, &primaries, curves);
    cmsFreeToneCurve(curve);
    if (!source)
    {
        return {};
    }
    auto transform = MakeTransform(source, TYPE_RGBA_8);
    cmsCloseProfile(source);
    return transform;
}
