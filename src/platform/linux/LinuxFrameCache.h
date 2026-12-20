#pragma once

#include "ImageDecoder.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "LinuxCmykProfile.h"
#include "LinuxImageFile.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

struct LinuxFrameKey
{
    std::string path;
    ImageSize target{};

    bool operator==(const LinuxFrameKey& other) const
    {
        return target.width == other.target.width && target.height == other.target.height && path == other.path;
    }

    bool operator<(const LinuxFrameKey& other) const
    {
        if (path != other.path)
        {
            return path < other.path;
        }
        if (target.width != other.target.width)
        {
            return target.width < other.target.width;
        }
        return target.height < other.target.height;
    }
};

struct LinuxFileStamp
{
    dev_t dev{};
    ino_t ino{};
    off_t size{};
    time_t mtime_sec{};
    long mtime_nsec{};
    time_t ctime_sec{};
    long ctime_nsec{};

    bool operator==(const LinuxFileStamp& other) const
    {
        return dev == other.dev && ino == other.ino && size == other.size && mtime_sec == other.mtime_sec &&
               mtime_nsec == other.mtime_nsec && ctime_sec == other.ctime_sec && ctime_nsec == other.ctime_nsec;
    }

    bool operator!=(const LinuxFileStamp& other) const
    {
        return !(*this == other);
    }
};

struct LinuxMappedFrame
{
    int width{};
    int height{};
    std::size_t stride{};
    PixelFormat format{PixelFormat::Rgba8};
    LinuxImageFile file{""};
    std::string backing_path;
    std::size_t byte_size{};
    std::optional<ImageFrame> memory_frame;

    bool IsFileBacked() const
    {
        return !backing_path.empty();
    }

    GBytes* MapBytes(GError** error = nullptr) const;
};

class LinuxFrameCache final
{
  public:
    static constexpr std::uint64_t kDefaultMinimumFreeBytes = 500ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t kDefaultWorkerCount = 2;

    using FreeSpaceQuery = std::function<std::optional<std::uint64_t>(const std::string& directory)>;

    struct Options
    {
        std::string base_directory;
        std::uint64_t min_free_bytes{kDefaultMinimumFreeBytes};
        std::size_t worker_count{kDefaultWorkerCount};
        FreeSpaceQuery free_space_query;
        CmykFallback cmyk_fallback{LoadCmykFallback};
    };

    struct LoadResult
    {
        std::optional<LinuxMappedFrame> frame;
        std::string error;
        bool from_cache{};
    };

    using LoadCallback = std::function<void(LoadResult)>;

    LinuxFrameCache();
    explicit LinuxFrameCache(Options options);
    ~LinuxFrameCache();

    LinuxFrameCache(const LinuxFrameCache&) = delete;
    LinuxFrameCache& operator=(const LinuxFrameCache&) = delete;

    std::optional<LinuxMappedFrame> Lookup(const std::string& path, ImageSize target);
    void Request(const std::string& path, ImageSize target, std::shared_ptr<std::atomic<bool>> cancelled,
                 LoadCallback callback);
    void SetPreloadQueue(std::vector<LinuxFrameKey> keys);
    void Remove(const std::string& path);
    void Clear();
    void WaitUntilIdle();

    struct Statistics
    {
        std::size_t frames{}, queued{}, preloading{}, busy{};
        std::uint64_t bytes{}, hits{}, decoded{}, failed{}, decode_us{}, preloaded{};
    };

    Statistics Snapshot() const;
    std::size_t CachedCount() const;
    std::uint64_t CachedBytes() const;
    const std::string& SessionDirectory() const
    {
        return session_dir_;
    }

  private:
    struct Waiter
    {
        std::uint64_t epoch{};
        std::shared_ptr<std::atomic<bool>> cancelled;
        LoadCallback callback;
    };

    struct CacheEntry
    {
        LinuxFrameKey key;
        LinuxFileStamp stamp;
        int width{};
        int height{};
        std::size_t stride{};
        PixelFormat format{PixelFormat::Rgba8};
        std::string backing_path;
        std::size_t byte_size{};
        std::list<LinuxFrameKey>::iterator lru_it;
    };

    struct PendingTask
    {
        LinuxFrameKey key;
        std::uint64_t epoch{};
        bool priority{};
    };

    void InitSessionDirectory();
    void CleanupSessionDirectory();
    void WorkerLoop();
    void ExecuteTask(const PendingTask& task);
    bool HasFreeSpaceFor(std::size_t bytes) const;
    bool EnsureSpaceForPriority(std::size_t bytes);
    std::string WriteTempFile(const ImageFrame& frame);
    void RemoveEntryLocked(std::map<LinuxFrameKey, CacheEntry>::iterator it);

    Statistics stats_;
    Options options_;
    std::string session_dir_;
    int lock_fd_{-1};

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable idle_cv_;
    bool stopping_{};
    std::uint64_t epoch_{1};
    std::uint64_t next_file_id_{1};
    std::uint64_t cached_bytes_{};
    std::size_t active_workers_{};

    std::map<LinuxFrameKey, CacheEntry> entries_;
    std::list<LinuxFrameKey> lru_;
    std::deque<PendingTask> priority_queue_;
    std::deque<PendingTask> preload_queue_;
    std::map<LinuxFrameKey, std::vector<Waiter>> waiters_;
    std::map<LinuxFrameKey, std::uint64_t> in_flight_;
    std::vector<std::thread> workers_;
};
