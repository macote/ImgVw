#pragma once

#include <lcms2.h>

#include <cstddef>
#include <memory>

constexpr std::size_t kMaxIccBytes = 16 * 1024 * 1024;

struct TransformDeleter
{
    void operator()(cmsHTRANSFORM transform) const
    {
        cmsDeleteTransform(transform);
    }
};

using IccTransform = std::unique_ptr<void, TransformDeleter>;
using CmykFallback = IccTransform (*)();

IccTransform CreateSrgbTransform(cmsHPROFILE source, cmsUInt32Number input_format);
IccTransform CreateSrgbTransform(const void* data, std::size_t size, cmsUInt32Number input_format);
IccTransform CreateRgbGammaTransform(double gamma, const cmsCIExyY& white, const cmsCIExyYTRIPLE& primaries);
