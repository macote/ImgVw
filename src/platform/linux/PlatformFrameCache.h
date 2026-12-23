#pragma once

#include "FrameCache.h"
#include "CmykProfile.h"
#include "PixelStore.h"

class PlatformFrameCache final : public FrameCache
{
  public:
    struct Options : PixelStore::Options
    {
        std::size_t worker_count{CachePolicy::kDefaultWorkers};
        CmykFallback cmyk_fallback{LoadCmykFallback};
    };

    PlatformFrameCache();
    explicit PlatformFrameCache(Options options);

    std::optional<std::uint64_t> LastFreeBytes() const
    {
        return pixels_->LastFreeBytes();
    }

    std::size_t WorkerCount() const
    {
        return worker_count_;
    }

  private:
    PlatformFrameCache(const Options& options, std::shared_ptr<PixelStore> pixels);
    std::shared_ptr<PixelStore> pixels_;
    std::size_t worker_count_;
};
