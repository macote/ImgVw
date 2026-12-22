#pragma once

#include "FrameCache.h"
#include "CmykProfile.h"
#include "PixelStore.h"

class PlatformFrameCache final : public FrameCache
{
  public:
    struct Options : PixelStore::Options
    {
        std::size_t worker_count{2};
        CmykFallback cmyk_fallback{LoadCmykFallback};
    };

    PlatformFrameCache();
    explicit PlatformFrameCache(Options options);
};
