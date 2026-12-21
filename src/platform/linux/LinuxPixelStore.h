#pragma once

#include "PixelStorage.h"

#include <atomic>

class LinuxPixelStore final : public IPixelStore
{
  public:
    static constexpr std::uint64_t kDefaultMinimumFreeBytes = 500ULL * 1024ULL * 1024ULL;
    using FreeSpaceQuery = std::function<std::optional<std::uint64_t>(const std::string&)>;

    struct Options
    {
        std::string base_directory;
        std::uint64_t min_free_bytes{kDefaultMinimumFreeBytes};
        FreeSpaceQuery free_space_query;
    };

    explicit LinuxPixelStore(Options options);
    ~LinuxPixelStore() override;

    bool HasSpaceFor(std::size_t bytes) const override;
    Result<StoredFrameHandle> Store(const ImageFrame& frame) override;
    bool Available(const StoredFrameHandle& handle) const override;
    void Release(const StoredFrameHandle& handle) override;

    const std::string& SessionDirectory() const
    {
        return session_dir_;
    }

  private:
    Options options_;
    std::string session_dir_;
    int lock_fd_{-1};
    std::atomic<std::uint64_t> next_file_id_{1};
};
