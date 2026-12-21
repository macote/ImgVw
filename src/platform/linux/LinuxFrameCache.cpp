#include "LinuxFrameCache.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <limits>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace
{
struct MmapLease
{
    void* data{};
    std::size_t size{};
};

void ReleaseMmapLease(gpointer ptr)
{
    auto* lease = static_cast<MmapLease*>(ptr);
    if (lease->data && lease->size > 0)
    {
        munmap(lease->data, lease->size);
    }
    delete lease;
}

void ReleasePixelBuffer(gpointer ptr)
{
    delete static_cast<std::shared_ptr<const ImageFrame::PixelBuffer>*>(ptr);
}

std::string DefaultCacheBaseDirectory()
{
    const char* env = g_getenv("XDG_CACHE_HOME");
    if (env && g_path_is_absolute(env))
    {
        g_autofree char* dir = g_build_filename(env, "imgvw", nullptr);
        return dir;
    }
    const char* cache = g_get_user_cache_dir();
    if (cache && g_path_is_absolute(cache))
    {
        g_autofree char* dir = g_build_filename(cache, "imgvw", nullptr);
        return dir;
    }
    g_autofree char* fallback = g_build_filename(g_get_home_dir(), ".cache", "imgvw", nullptr);
    return fallback;
}

std::optional<std::uint64_t> DefaultFreeSpaceQuery(const std::string& directory)
{
    struct statvfs fs{};
    if (statvfs(directory.c_str(), &fs) != 0)
    {
        return std::nullopt;
    }
    const auto block_size = static_cast<std::uint64_t>(fs.f_frsize ? fs.f_frsize : fs.f_bsize);
    const auto avail_blocks = static_cast<std::uint64_t>(fs.f_bavail);
    if (block_size == 0)
    {
        return 0;
    }
    if (avail_blocks > std::numeric_limits<std::uint64_t>::max() / block_size)
    {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return avail_blocks * block_size;
}

bool CaptureTargetStamp(const char* path, LinuxFileStamp* stamp)
{
    struct stat st{};
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
    {
        return false;
    }
    stamp->dev = st.st_dev;
    stamp->ino = st.st_ino;
    stamp->size = st.st_size;
    stamp->mtime_sec = st.st_mtim.tv_sec;
    stamp->mtime_nsec = st.st_mtim.tv_nsec;
    stamp->ctime_sec = st.st_ctim.tv_sec;
    stamp->ctime_nsec = st.st_ctim.tv_nsec;
    return true;
}

void RemoveDirectoryContents(const std::string& dir_path)
{
    g_autoptr(GDir) dir = g_dir_open(dir_path.c_str(), 0, nullptr);
    if (!dir)
    {
        return;
    }
    while (const char* name = g_dir_read_name(dir))
    {
        g_autofree char* child = g_build_filename(dir_path.c_str(), name, nullptr);
        g_unlink(child);
    }
    g_rmdir(dir_path.c_str());
}

void ReapStaleSessions(const std::string& base_dir)
{
    g_autoptr(GDir) dir = g_dir_open(base_dir.c_str(), 0, nullptr);
    if (!dir)
    {
        return;
    }
    while (const char* name = g_dir_read_name(dir))
    {
        if (!g_str_has_prefix(name, "session-"))
        {
            continue;
        }
        g_autofree char* session_path = g_build_filename(base_dir.c_str(), name, nullptr);
        if (!g_file_test(session_path, G_FILE_TEST_IS_DIR))
        {
            continue;
        }
        g_autofree char* lock_path = g_build_filename(session_path, ".lock", nullptr);
        const int fd = open(lock_path, O_RDWR | O_CLOEXEC);
        if (fd < 0)
        {
            continue;
        }
        const bool unlocked = flock(fd, LOCK_EX | LOCK_NB) == 0;
        if (unlocked)
        {
            RemoveDirectoryContents(session_path);
        }
        close(fd);
    }
}

bool WriteAll(int fd, const std::uint8_t* data, std::size_t size)
{
    std::size_t written = 0;
    while (written < size)
    {
        const ssize_t count = write(fd, data + written, size - written);
        if (count < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        if (count == 0)
        {
            return false;
        }
        written += static_cast<std::size_t>(count);
    }
    return true;
}

bool IsCancelled(const std::shared_ptr<std::atomic<bool>>& token)
{
    return token && token->load(std::memory_order_acquire);
}
} // namespace

GBytes* LinuxMappedFrame::MapBytes(GError** error) const
{
    if (!backing_path.empty())
    {
        const int fd = open(backing_path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
        {
            const int code = errno;
            g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(code), g_strerror(code));
            return nullptr;
        }
        struct stat st{};
        if (fstat(fd, &st) != 0 || st.st_size <= 0 || static_cast<std::size_t>(st.st_size) != byte_size)
        {
            close(fd);
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cached frame file is invalid.");
            return nullptr;
        }
        void* data = mmap(nullptr, byte_size, PROT_READ, MAP_PRIVATE, fd, 0);
        const int map_errno = errno;
        close(fd);
        if (data == MAP_FAILED)
        {
            g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(map_errno), g_strerror(map_errno));
            return nullptr;
        }
        madvise(data, byte_size, MADV_WILLNEED);
        return g_bytes_new_with_free_func(data, byte_size, ReleaseMmapLease, new MmapLease{data, byte_size});
    }

    if (memory_frame && memory_frame->pixels())
    {
        auto* held = new std::shared_ptr<const ImageFrame::PixelBuffer>(memory_frame->pixels());
        return g_bytes_new_with_free_func((*held)->data(), (*held)->size(), ReleasePixelBuffer, held);
    }

    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Frame has no pixel data.");
    return nullptr;
}

LinuxFrameCache::LinuxFrameCache() : LinuxFrameCache(Options{}) {}

LinuxFrameCache::LinuxFrameCache(Options options) : options_(std::move(options))
{
    if (options_.base_directory.empty())
    {
        options_.base_directory = DefaultCacheBaseDirectory();
    }
    if (!options_.free_space_query)
    {
        options_.free_space_query = DefaultFreeSpaceQuery;
    }
    if (options_.worker_count == 0)
    {
        options_.worker_count = 1;
    }

    InitSessionDirectory();
    workers_.reserve(options_.worker_count);
    for (std::size_t i = 0; i < options_.worker_count; ++i)
    {
        workers_.emplace_back(&LinuxFrameCache::WorkerLoop, this);
    }
}

LinuxFrameCache::~LinuxFrameCache()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        priority_queue_.clear();
        preload_queue_.clear();
        waiters_.clear();
    }
    cv_.notify_all();
    for (auto& worker : workers_)
    {
        if (worker.joinable())
        {
            worker.join();
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [key, entry] : entries_)
        {
            if (!entry.backing_path.empty())
            {
                g_unlink(entry.backing_path.c_str());
            }
        }
        entries_.clear();
        lru_.clear();
        cached_bytes_ = 0;
    }
    CleanupSessionDirectory();
}

void LinuxFrameCache::InitSessionDirectory()
{
    if (g_mkdir_with_parents(options_.base_directory.c_str(), 0700) != 0)
    {
        return;
    }
    ReapStaleSessions(options_.base_directory);

    g_autofree char* tmpl = g_build_filename(options_.base_directory.c_str(), "session-XXXXXX", nullptr);
    char* created = g_mkdtemp_full(tmpl, 0700);
    if (!created)
    {
        return;
    }
    session_dir_ = created;

    g_autofree char* lock_path = g_build_filename(session_dir_.c_str(), ".lock", nullptr);
    lock_fd_ = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd_ >= 0)
    {
        flock(lock_fd_, LOCK_EX | LOCK_NB);
    }
}

void LinuxFrameCache::CleanupSessionDirectory()
{
    if (session_dir_.empty())
    {
        return;
    }
    RemoveDirectoryContents(session_dir_);
    if (lock_fd_ >= 0)
    {
        close(lock_fd_);
        lock_fd_ = -1;
    }
    session_dir_.clear();
}

bool LinuxFrameCache::HasFreeSpaceFor(std::size_t bytes) const
{
    if (session_dir_.empty())
    {
        return false;
    }
    const auto available = options_.free_space_query(session_dir_);
    if (!available || *available <= options_.min_free_bytes)
    {
        return false;
    }
    return (*available - options_.min_free_bytes) >= static_cast<std::uint64_t>(bytes);
}

bool LinuxFrameCache::EnsureSpaceForPriority(std::size_t bytes)
{
    if (HasFreeSpaceFor(bytes))
    {
        return true;
    }
    while (true)
    {
        std::string victim_path;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (lru_.empty())
            {
                return false;
            }
            const auto oldest_key = lru_.front();
            auto it = entries_.find(oldest_key);
            if (it != entries_.end())
            {
                victim_path = std::move(it->second.backing_path);
                cached_bytes_ -= it->second.byte_size;
                lru_.erase(it->second.lru_it);
                entries_.erase(it);
            }
            else
            {
                lru_.pop_front();
            }
        }
        if (!victim_path.empty())
        {
            g_unlink(victim_path.c_str());
        }
        if (HasFreeSpaceFor(bytes))
        {
            return true;
        }
    }
}

std::string LinuxFrameCache::WriteTempFile(const ImageFrame& frame)
{
    if (session_dir_.empty() || !frame.pixels() || frame.pixels()->empty())
    {
        return {};
    }

    std::uint64_t id{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        id = next_file_id_++;
    }

    g_autofree char* filename = g_strdup_printf("f-%llu.raw", static_cast<unsigned long long>(id));
    g_autofree char* full_path = g_build_filename(session_dir_.c_str(), filename, nullptr);
    const int fd = open(full_path, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        return {};
    }

    const auto& pixels = *frame.pixels();
    const bool ok = WriteAll(fd, pixels.data(), pixels.size());
    const bool closed = close(fd) == 0;
    if (!ok || !closed)
    {
        g_unlink(full_path);
        return {};
    }
    return full_path;
}

void LinuxFrameCache::RemoveEntryLocked(std::map<LinuxFrameKey, CacheEntry>::iterator it)
{
    if (!it->second.backing_path.empty())
    {
        g_unlink(it->second.backing_path.c_str());
    }
    cached_bytes_ -= it->second.byte_size;
    lru_.erase(it->second.lru_it);
    entries_.erase(it);
}

std::optional<LinuxMappedFrame> LinuxFrameCache::Lookup(const std::string& path, ImageSize target)
{
    LinuxImageFile file(path);
    LinuxFileStamp stamp{};
    if (!file.Capture() || !CaptureTargetStamp(path.c_str(), &stamp))
    {
        return std::nullopt;
    }

    const LinuxFrameKey key{path, target};
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find(key);
    if (it == entries_.end())
    {
        return std::nullopt;
    }
    if (it->second.stamp != stamp || !g_file_test(it->second.backing_path.c_str(), G_FILE_TEST_IS_REGULAR))
    {
        RemoveEntryLocked(it);
        return std::nullopt;
    }

    lru_.splice(lru_.end(), lru_, it->second.lru_it);
    ++stats_.hits;
    LinuxMappedFrame result;
    result.width = it->second.width;
    result.height = it->second.height;
    result.stride = it->second.stride;
    result.format = it->second.format;
    result.file = file;
    result.backing_path = it->second.backing_path;
    result.byte_size = it->second.byte_size;
    return result;
}

void LinuxFrameCache::Request(const std::string& path, ImageSize target, std::shared_ptr<std::atomic<bool>> cancelled,
                              LoadCallback callback)
{
    if (auto hit = Lookup(path, target))
    {
        if (!IsCancelled(cancelled) && callback)
        {
            callback(LoadResult{std::move(hit), {}, true});
        }
        return;
    }

    const LinuxFrameKey key{path, target};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_)
        {
            return;
        }
        // Drop cancelled waiters and any queued priority tasks whose waiters are all cancelled.
        for (auto it = waiters_.begin(); it != waiters_.end();)
        {
            auto& list = it->second;
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [](const Waiter& w) { return IsCancelled(w.cancelled); }),
                       list.end());
            it = list.empty() ? waiters_.erase(it) : std::next(it);
        }
        priority_queue_.erase(
            std::remove_if(priority_queue_.begin(), priority_queue_.end(),
                           [this, &key](const PendingTask& t) {
                               return t.key == key || waiters_.find(t.key) == waiters_.end();
                           }),
            priority_queue_.end());

        waiters_[key].push_back({epoch_, std::move(cancelled), std::move(callback)});

        // If already decoding on a worker for the current epoch, the waiter will receive its completion.
        auto flight = in_flight_.find(key);
        if (flight != in_flight_.end() && flight->second == epoch_)
        {
            return;
        }

        // Remove any duplicate from the background queue.
        preload_queue_.erase(
            std::remove_if(preload_queue_.begin(), preload_queue_.end(),
                           [&key](const PendingTask& t) { return t.key == key; }),
            preload_queue_.end());

        priority_queue_.push_front(PendingTask{key, epoch_, true});
    }
    cv_.notify_one();
}

void LinuxFrameCache::SetPreloadQueue(std::vector<LinuxFrameKey> keys)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_)
        {
            return;
        }
        preload_queue_.clear();
        for (auto& key : keys)
        {
            if (entries_.find(key) != entries_.end())
            {
                continue;
            }
            auto flight = in_flight_.find(key);
            if (flight != in_flight_.end() && flight->second == epoch_)
            {
                continue;
            }
            const bool already_priority =
                std::any_of(priority_queue_.begin(), priority_queue_.end(),
                            [&key](const PendingTask& t) { return t.key == key; });
            if (already_priority)
            {
                continue;
            }
            preload_queue_.push_back(PendingTask{std::move(key), epoch_, false});
        }
    }
    cv_.notify_all();
}

void LinuxFrameCache::Remove(const std::string& path)
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = entries_.begin(); it != entries_.end();)
    {
        if (it->first.path == path)
        {
            auto next = std::next(it);
            RemoveEntryLocked(it);
            it = next;
        }
        else
        {
            ++it;
        }
    }
    auto match = [&path](const PendingTask& t) { return t.key.path == path; };
    preload_queue_.erase(std::remove_if(preload_queue_.begin(), preload_queue_.end(), match), preload_queue_.end());
    priority_queue_.erase(std::remove_if(priority_queue_.begin(), priority_queue_.end(), match), priority_queue_.end());
}

void LinuxFrameCache::Clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    ++epoch_;
    preload_queue_.clear();
    priority_queue_.clear();
    waiters_.clear();
    for (auto it = entries_.begin(); it != entries_.end();)
    {
        auto next = std::next(it);
        RemoveEntryLocked(it);
        it = next;
    }
}

void LinuxFrameCache::WaitUntilIdle()
{
    std::unique_lock<std::mutex> lock(mutex_);
    idle_cv_.wait(lock, [this]() {
        return active_workers_ == 0 && priority_queue_.empty() && preload_queue_.empty();
    });
}

std::size_t LinuxFrameCache::CachedCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

std::uint64_t LinuxFrameCache::CachedBytes() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cached_bytes_;
}

void LinuxFrameCache::WorkerLoop()
{
    while (true)
    {
        PendingTask task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() {
                return stopping_ || !priority_queue_.empty() || !preload_queue_.empty();
            });
            if (stopping_)
            {
                return;
            }
            if (!priority_queue_.empty())
            {
                task = std::move(priority_queue_.front());
                priority_queue_.pop_front();
            }
            else
            {
                task = std::move(preload_queue_.front());
                preload_queue_.pop_front();
            }
            in_flight_[task.key] = task.epoch;
            ++active_workers_;
            if (!task.priority)
            {
                ++stats_.preloading;
            }
        }

        ExecuteTask(task);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto flight = in_flight_.find(task.key);
            if (flight != in_flight_.end() && flight->second == task.epoch)
            {
                in_flight_.erase(flight);
            }
            --active_workers_;
            if (!task.priority)
            {
                --stats_.preloading;
            }
            if (active_workers_ == 0 && priority_queue_.empty() && preload_queue_.empty())
            {
                idle_cv_.notify_all();
            }
        }
    }
}

void LinuxFrameCache::ExecuteTask(const PendingTask& task)
{
    // Atomically clear in_flight_ and collect matching-epoch waiters so no waiter can ever be stranded.
    auto finish_and_take_waiters = [this, &task]() {
        std::vector<Waiter> list;
        std::lock_guard<std::mutex> lock(mutex_);
        auto flight = in_flight_.find(task.key);
        if (flight != in_flight_.end() && flight->second == task.epoch)
        {
            in_flight_.erase(flight);
        }
        auto it = waiters_.find(task.key);
        if (it != waiters_.end())
        {
            auto& pending = it->second;
            std::vector<Waiter> remaining;
            for (auto& waiter : pending)
            {
                if (waiter.epoch == task.epoch)
                {
                    list.push_back(std::move(waiter));
                }
                else
                {
                    remaining.push_back(std::move(waiter));
                }
            }
            if (remaining.empty())
            {
                waiters_.erase(it);
            }
            else
            {
                pending = std::move(remaining);
            }
        }
        return list;
    };

    auto has_live_waiters = [this, &task]() {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = waiters_.find(task.key);
        if (it == waiters_.end())
        {
            return false;
        }
        return std::any_of(it->second.begin(), it->second.end(), [&task](const Waiter& w) {
            return w.epoch == task.epoch && !IsCancelled(w.cancelled);
        });
    };

    const bool priority_work = task.priority || has_live_waiters();
    if (!priority_work)
    {
        bool skip = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = waiters_.find(task.key);
            const bool promoted = it != waiters_.end() &&
                                  std::any_of(it->second.begin(), it->second.end(), [&task](const Waiter& w) {
                                      return w.epoch == task.epoch && !IsCancelled(w.cancelled);
                                  });
            if (!promoted && (stopping_ || task.epoch != epoch_ || entries_.find(task.key) != entries_.end()))
            {
                skip = true;
            }
        }
        if (skip)
        {
            return;
        }
        // Skip background preloading when free disk space is already at or below the threshold.
        if (!HasFreeSpaceFor(1))
        {
            bool promoted = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                preload_queue_.clear();
                auto it = waiters_.find(task.key);
                promoted = it != waiters_.end() &&
                           std::any_of(it->second.begin(), it->second.end(), [&task](const Waiter& w) {
                               return w.epoch == task.epoch && !IsCancelled(w.cancelled);
                           });
            }
            if (!promoted)
            {
                return;
            }
        }
    }
    else if (!has_live_waiters())
    {
        // All foreground waiters for this key were cancelled before decode started.
        finish_and_take_waiters();
        return;
    }

    auto deliver = [&](LoadResult result) {
        auto list = finish_and_take_waiters();
        for (auto& waiter : list)
        {
            if (!IsCancelled(waiter.cancelled) && waiter.callback)
            {
                waiter.callback(result);
            }
        }
    };

    LinuxImageFile file(task.key.path);
    LinuxFileStamp stamp{};
    if (!file.Capture() || !CaptureTargetStamp(task.key.path.c_str(), &stamp))
    {
        deliver(LoadResult{std::nullopt, "Select a local image file.", false});
        return;
    }

    GError* map_error = nullptr;
    g_autoptr(GMappedFile) mapping = g_mapped_file_new(task.key.path.c_str(), false, &map_error);
    if (!mapping)
    {
        std::string message = map_error ? map_error->message : "Could not open the image file.";
        g_clear_error(&map_error);
        deliver(LoadResult{std::nullopt, std::move(message), false});
        return;
    }

    const auto start = g_get_monotonic_time();
    std::optional<ImageFrame> decoded;
    std::string decode_error;
    try
    {
        auto result = DecodeImage(g_mapped_file_get_contents(mapping), g_mapped_file_get_length(mapping),
                                  options_.cmyk_fallback, task.key.target);
        if (result)
        {
            decoded = std::move(result).Value();
        }
        else
        {
            decode_error = result.Error().message;
        }
    }
    catch (const std::bad_alloc&)
    {
        deliver(LoadResult{std::nullopt, "Insufficient memory to open the image.", false});
        return;
    }

    const auto elapsed = g_get_monotonic_time() - start;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (decoded)
        {
            ++stats_.decoded;
            stats_.decode_us += elapsed;
            if (!task.priority)
            {
                ++stats_.preloaded;
            }
        }
        else
        {
            ++stats_.failed;
        }
    }
    if (!decoded || !decoded->pixels() || decoded->pixels()->empty())
    {
        deliver(LoadResult{std::nullopt, decoded ? "Empty image buffer." : std::move(decode_error), false});
        return;
    }

    const bool still_priority = task.priority || has_live_waiters();
    const std::size_t byte_size = decoded->pixels()->size();
    bool epoch_current = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        epoch_current = !stopping_ && task.epoch == epoch_;
    }

    std::string temp_path;
    if (epoch_current)
    {
        const bool can_store =
            still_priority ? EnsureSpaceForPriority(byte_size) : HasFreeSpaceFor(byte_size);
        if (can_store)
        {
            temp_path = WriteTempFile(*decoded);
        }
        else if (!still_priority)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            preload_queue_.clear();
        }
    }

    LinuxMappedFrame result;
    result.width = decoded->width();
    result.height = decoded->height();
    result.stride = decoded->stride();
    result.format = decoded->format();
    result.file = file;
    result.byte_size = byte_size;

    if (!temp_path.empty())
    {
        // Confirm the file still exists and wasn't replaced/removed while decoding.
        LinuxFileStamp current_stamp{};
        const bool unchanged = CaptureTargetStamp(task.key.path.c_str(), &current_stamp) && current_stamp == stamp;
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stopping_ && task.epoch == epoch_ && unchanged)
        {
            auto existing = entries_.find(task.key);
            if (existing != entries_.end())
            {
                RemoveEntryLocked(existing);
            }
            lru_.push_back(task.key);
            auto lru_it = std::prev(lru_.end());
            CacheEntry entry;
            entry.key = task.key;
            entry.stamp = stamp;
            entry.width = decoded->width();
            entry.height = decoded->height();
            entry.stride = decoded->stride();
            entry.format = decoded->format();
            entry.backing_path = temp_path;
            entry.byte_size = byte_size;
            entry.lru_it = lru_it;
            entries_.emplace(task.key, std::move(entry));
            cached_bytes_ += byte_size;
            result.backing_path = std::move(temp_path);
        }
        else
        {
            g_unlink(temp_path.c_str());
            result.memory_frame = std::move(decoded);
        }
    }
    else
    {
        result.memory_frame = std::move(decoded);
    }

    deliver(LoadResult{std::move(result), {}, false});
}

LinuxFrameCache::Statistics LinuxFrameCache::Snapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = stats_;
    result.frames = entries_.size();
    result.bytes = cached_bytes_;
    result.queued = preload_queue_.size();
    result.busy = active_workers_;
    return result;
}
