#pragma once

#include "CachePolicy.h"
#include "PixelStorage.h"

#include <atomic>

class PixelStore final : public IPixelStore
{
  public:
    static constexpr std::uint64_t kDefaultMinimumFreeBytes = CachePolicy::kFreeSpaceReserve;
    using FreeSpaceQuery = std::function<std::optional<std::uint64_t>(const std::string&)>;

    struct Options
    {
        std::string base_directory;
        std::uint64_t min_free_bytes{kDefaultMinimumFreeBytes};
        FreeSpaceQuery free_space_query;
    };

    explicit PixelStore(Options options);
    ~PixelStore() override;

    bool HasSpaceFor(std::size_t bytes) const override;
    Result<StoredFrameHandle> Store(const ImageFrame& frame) override;
    bool Available(const StoredFrameHandle& handle) const override;
    void Release(const StoredFrameHandle& handle) override;

    // The last worker-side capacity check, without filesystem I/O on the UI thread.
    std::optional<std::uint64_t> LastFreeBytes() const
    {
        const auto value = last_free_bytes_.load(std::memory_order_relaxed);
        return value == UINT64_MAX ? std::nullopt : std::optional<std::uint64_t>(value);
    }

    const std::string& SessionDirectory() const
    {
        return session_dir_;
    }

  private:
    mutable std::atomic<std::uint64_t> last_free_bytes_{UINT64_MAX};
    Options options_;
    std::string session_dir_;
    int lock_fd_{-1};
    std::atomic<std::uint64_t> next_file_id_{1};
};
