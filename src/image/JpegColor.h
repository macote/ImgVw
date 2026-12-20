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

using JpegTransform = std::unique_ptr<void, TransformDeleter>;
using CmykFallback = JpegTransform (*)();

JpegTransform CreateJpegTransform(const void* data, std::size_t size, cmsColorSpaceSignature space);
