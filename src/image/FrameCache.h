#pragma once

#include "ImageGeometry.h"
#include "PixelStorage.h"
#include "PlatformPath.h"

#include <any>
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
#include <vector>

struct FrameKey
{
    PlatformPath path;
    ImageSize target{};

    bool operator==(const FrameKey& other) const
    {
        return target.width == other.target.width && target.height == other.target.height && path == other.path;
    }

    bool operator<(const FrameKey& other) const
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

struct FileStamp
{
    std::uint64_t dev{};
    std::uint64_t ino{};
    std::int64_t size{};
    std::int64_t mtime_sec{};
    long mtime_nsec{};
    std::int64_t ctime_sec{};
    long ctime_nsec{};

    bool operator==(const FileStamp& other) const
    {
        return dev == other.dev && ino == other.ino && size == other.size && mtime_sec == other.mtime_sec &&
               mtime_nsec == other.mtime_nsec && ctime_sec == other.ctime_sec && ctime_nsec == other.ctime_nsec;
    }

    bool operator!=(const FileStamp& other) const
    {
        return !(*this == other);
    }
};

struct SourceFile
{
    FileStamp stamp;
    // Native directory entry captured before reading, for safe removal of the displayed file.
    std::any identity;
};

class IFileReader
{
  public:
    virtual ~IFileReader() = default;
    virtual Result<SourceFile> Capture(const PlatformPath& path) const = 0;
    virtual Result<PixelBufferLease> Read(const PlatformPath& path) const = 0;
};

class ITaskExecutor
{
  public:
    virtual ~ITaskExecutor() = default;
    // Each wake schedules workers to call run_one until it returns false. Stop joins all workers.
    virtual void Start(std::function<bool()> run_one) = 0;
    virtual void Wake() = 0;
    virtual void Stop() = 0;
};

struct CachedFrame : StoredFrameHandle
{
    CachedFrame(StoredFrameHandle handle, std::any source)
        : StoredFrameHandle(std::move(handle)), identity(std::move(source))
    {
    }

    std::any identity;
};

class FrameCache
{
  public:
    using Decoder = std::function<Result<ImageFrame>(const PixelBufferLease&, ImageSize)>;

    struct LoadResult
    {
        std::optional<CachedFrame> frame;
        std::string error;
        bool from_cache{};
    };

    using LoadCallback = std::function<void(LoadResult)>;

    FrameCache(std::shared_ptr<IPixelStore> store, std::unique_ptr<IFileReader> reader,
               std::unique_ptr<ITaskExecutor> executor, Decoder decode, std::size_t worker_count = 1);
    virtual ~FrameCache();

    FrameCache(const FrameCache&) = delete;
    FrameCache& operator=(const FrameCache&) = delete;

    std::optional<CachedFrame> Lookup(const PlatformPath& path, ImageSize target);
    void Request(const PlatformPath& path, ImageSize target, std::shared_ptr<std::atomic<bool>> cancelled,
                 LoadCallback callback);
    void SetPreloadQueue(std::vector<FrameKey> keys);
    void Remove(const PlatformPath& path);
    void Clear();
    void WaitUntilIdle();

    struct TargetStatistics
    {
        ImageSize target{};
        std::size_t frames{}, loading{}, queued{}, failed{};
        std::uint64_t bytes{};
    };

    struct Statistics
    {
        std::size_t frames{}, queued{}, preloading{}, busy{};
        std::uint64_t bytes{}, hits{}, decoded{}, failed{}, decode_us{}, preloaded{};
        std::vector<TargetStatistics> targets;
    };

    Statistics Snapshot() const;
    std::size_t CachedCount() const;
    std::uint64_t CachedBytes() const;

  private:
    struct Waiter
    {
        std::shared_ptr<std::atomic<bool>> cancelled;
        LoadCallback callback;
    };

    struct CacheEntry
    {
        FileStamp stamp;
        StoredFrameHandle handle;
        std::list<FrameKey>::iterator lru_it;
    };

    struct PendingTask
    {
        FrameKey key;
        std::uint64_t epoch{};
        bool priority{};
    };

    bool CurrentLocked(const PendingTask& task) const;
    bool HasWaitersLocked(const FrameKey& key) const;
    void Finish(const PendingTask& task, LoadResult result);
    bool RunOne();
    void ExecuteTask(const PendingTask& task);
    bool EnsureSpaceForPriority(const PendingTask& task, std::size_t bytes);
    void RemoveEntryLocked(std::map<FrameKey, CacheEntry>::iterator it);

    Statistics stats_;
    std::shared_ptr<IPixelStore> store_;
    std::unique_ptr<IFileReader> reader_;
    std::unique_ptr<ITaskExecutor> executor_;
    Decoder decode_;
    const std::size_t preload_limit_;

    std::mutex spill_mutex_;
    mutable std::mutex mutex_;
    std::condition_variable idle_cv_;
    bool stopping_{};
    std::uint64_t epoch_{1};
    std::uint64_t cached_bytes_{};
    std::size_t active_workers_{};

    struct InFlight
    {
        std::uint64_t epoch{};
        bool preload_wanted{};
    };

    std::map<FrameKey, CacheEntry> entries_;
    std::list<FrameKey> lru_;
    std::deque<PendingTask> priority_queue_;
    std::deque<PendingTask> preload_queue_;
    std::map<FrameKey, std::vector<Waiter>> waiters_;
    std::map<FrameKey, InFlight> in_flight_;
    // Keep the last failed generation per image and resolution until retry or invalidation.
    std::map<FrameKey, InFlight> failures_;
};
