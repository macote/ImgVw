#pragma once

#include "FrameCache.h"
#include "LinuxCmykProfile.h"
#include "LinuxPixelStore.h"

class LinuxFrameCache final : public FrameCache
{
  public:
    struct Options : LinuxPixelStore::Options
    {
        std::size_t worker_count{2};
        CmykFallback cmyk_fallback{LoadCmykFallback};
    };

    LinuxFrameCache();
    explicit LinuxFrameCache(Options options);
};
