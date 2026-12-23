#include "FrameCache.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace
{
bool IsCancelled(const std::shared_ptr<std::atomic<bool>>& token)
{
    return token && token->load(std::memory_order_acquire);
}
} // namespace

FrameCache::FrameCache(std::shared_ptr<IPixelStore> store, std::unique_ptr<IFileReader> reader,
                       std::unique_ptr<ITaskExecutor> executor, Decoder decode, std::size_t worker_count)
    : store_(std::move(store)), reader_(std::move(reader)), executor_(std::move(executor)), decode_(std::move(decode)),
      preload_limit_(worker_count > 1 ? worker_count - 1 : 1)
{
    executor_->Start([this] { return RunOne(); });
}

FrameCache::~FrameCache()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        in_flight_.clear();
    }
    executor_->Stop();
    Clear();
}

bool FrameCache::EnsureSpaceForPriority(const PendingTask& task, std::size_t bytes)
{
    while (!store_->HasSpaceFor(bytes))
    {
        std::optional<StoredFrameHandle> victim;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!CurrentLocked(task) || !HasWaitersLocked(task.key) || lru_.empty())
            {
                return false;
            }
            auto it = entries_.find(lru_.front());
            victim = std::move(it->second.handle);
            cached_bytes_ -= victim->byte_size;
            lru_.pop_front();
            entries_.erase(it);
        }
        store_->Release(*victim);
    }
    return true;
}

void FrameCache::RemoveEntryLocked(std::map<FrameKey, CacheEntry>::iterator it)
{
    store_->Release(it->second.handle);
    cached_bytes_ -= it->second.handle.byte_size;
    lru_.erase(it->second.lru_it);
    entries_.erase(it);
}

std::optional<CachedFrame> FrameCache::Lookup(const PlatformPath& path, ImageSize target)
{
    // A cold request must not stat the source on the UI thread. Only validate actual hits.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!entries_.count({path, target}))
        {
            return std::nullopt;
        }
    }
    auto source = reader_->Capture(path);
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = entries_.find({path, target});
    if (it == entries_.end())
    {
        return std::nullopt;
    }
    if (!source || it->second.stamp != source->stamp || !store_->Available(it->second.handle))
    {
        RemoveEntryLocked(it);
        return std::nullopt;
    }
    lru_.splice(lru_.end(), lru_, it->second.lru_it);
    ++stats_.hits;
    return CachedFrame(it->second.handle, std::move(source.Value().identity));
}

void FrameCache::Request(const PlatformPath& path, ImageSize target, std::shared_ptr<std::atomic<bool>> cancelled,
                         LoadCallback callback)
{
    if (IsCancelled(cancelled))
    {
        return;
    }
    const FrameKey key{path, target};
    for (;;)
    {
        if (auto hit = Lookup(path, target))
        {
            if (!IsCancelled(cancelled) && callback)
            {
                callback(LoadResult{std::move(hit), {}, true});
            }
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        // A worker may have committed a hit since Lookup released the lock.
        if (entries_.find(key) != entries_.end())
        {
            continue;
        }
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

        waiters_[key].push_back({std::move(cancelled), std::move(callback)});

        // If already decoding on a worker for the current epoch, the waiter will receive its completion.
        auto flight = in_flight_.find(key);
        if (flight != in_flight_.end())
        {
            return;
        }

        // Remove any duplicate from the background queue.
        preload_queue_.erase(
            std::remove_if(preload_queue_.begin(), preload_queue_.end(),
                           [&key](const PendingTask& t) { return t.key == key; }),
            preload_queue_.end());

        failures_.erase(key);
        priority_queue_.push_front(PendingTask{key, 0, true});
        break;
    }
    executor_->Wake();
}

void FrameCache::SetPreloadQueue(std::vector<FrameKey> keys)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_)
        {
            return;
        }
        preload_queue_.clear();
        std::set<FrameKey> seen;
        for (auto& key : keys)
        {
            // Only a direct request should retry an unavailable or corrupt file.
            if (!seen.insert(key).second || entries_.count(key) || failures_.count(key))
            {
                continue;
            }
            auto flight = in_flight_.find(key);
            if (flight != in_flight_.end())
            {
                flight->second.preload_wanted = true;
                continue;
            }
            const bool already_priority =
                std::any_of(priority_queue_.begin(), priority_queue_.end(),
                            [&key](const PendingTask& t) { return t.key == key; });
            if (already_priority)
            {
                continue;
            }
            preload_queue_.push_back(PendingTask{std::move(key), 0, false});
        }
    }
    idle_cv_.notify_all();
    executor_->Wake();
}

void FrameCache::Remove(const PlatformPath& path)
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
    for (auto it = failures_.begin(); it != failures_.end();)
    {
        it = it->first.path == path ? failures_.erase(it) : std::next(it);
    }
    for (auto it = in_flight_.begin(); it != in_flight_.end();)
    {
        it = it->first.path == path ? in_flight_.erase(it) : std::next(it);
    }
    for (auto it = waiters_.begin(); it != waiters_.end();)
    {
        it = it->first.path == path ? waiters_.erase(it) : std::next(it);
    }
    idle_cv_.notify_all();
    auto match = [&path](const PendingTask& t) { return t.key.path == path; };
    preload_queue_.erase(std::remove_if(preload_queue_.begin(), preload_queue_.end(), match), preload_queue_.end());
    priority_queue_.erase(std::remove_if(priority_queue_.begin(), priority_queue_.end(), match), priority_queue_.end());
}

void FrameCache::Clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    in_flight_.clear();
    failures_.clear();
    idle_cv_.notify_all();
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

void FrameCache::WaitUntilIdle()
{
    std::unique_lock<std::mutex> lock(mutex_);
    idle_cv_.wait(lock, [this]() {
        return active_workers_ == 0 && priority_queue_.empty() && preload_queue_.empty();
    });
}

std::size_t FrameCache::CachedCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

std::uint64_t FrameCache::CachedBytes() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cached_bytes_;
}

bool FrameCache::CurrentLocked(const PendingTask& task) const
{
    const auto flight = in_flight_.find(task.key);
    return flight != in_flight_.end() && flight->second.epoch == task.epoch;
}

bool FrameCache::RunOne()
{
    PendingTask task;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& queue = priority_queue_.empty() ? preload_queue_ : priority_queue_;
        // Leave a worker free for visible images when multiple decoders are available.
        if (stopping_ || queue.empty() || (priority_queue_.empty() && stats_.preloading >= preload_limit_))
        {
            return false;
        }
        task = std::move(queue.front());
        queue.pop_front();
        // A new flight always gets a distinct generation, including after a single-path removal.
        task.epoch = epoch_++;
        in_flight_[task.key] = {task.epoch, false};
        ++active_workers_;
        if (!task.priority)
        {
            ++stats_.preloading;
        }
    }

    try
    {
        ExecuteTask(task);
    }
    catch (const std::bad_alloc&)
    {
        Finish(task, {std::nullopt, "Insufficient memory to open the image.", false});
    }

    std::lock_guard<std::mutex> lock(mutex_);
    --active_workers_;
    if (!task.priority)
    {
        --stats_.preloading;
    }
    if (!active_workers_ && priority_queue_.empty() && preload_queue_.empty())
    {
        idle_cv_.notify_all();
    }
    return true;
}

bool FrameCache::HasWaitersLocked(const FrameKey& key) const
{
    auto it = waiters_.find(key);
    return it != waiters_.end() && std::any_of(it->second.begin(), it->second.end(),
                                              [](const Waiter& w) { return !IsCancelled(w.cancelled); });
}

void FrameCache::Finish(const PendingTask& task, LoadResult result)
{
    std::vector<Waiter> list;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!CurrentLocked(task))
        {
            return;
        }
        auto flight = in_flight_.extract(task.key);
        if (!result.frame)
        {
            // Reuse the node so recording an allocation failure needs no further allocation.
            failures_.insert(std::move(flight));
            ++stats_.failed;
        }
        auto it = waiters_.find(task.key);
        if (it != waiters_.end())
        {
            list = std::move(it->second);
            waiters_.erase(it);
        }
    }
    for (auto& waiter : list)
    {
        if (!IsCancelled(waiter.cancelled) && waiter.callback)
        {
            waiter.callback(result);
        }
    }
}

void FrameCache::ExecuteTask(const PendingTask& task)
{
    const bool low_space = !task.priority && !store_->HasSpaceFor(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!CurrentLocked(task))
        {
            return;
        }
        if (low_space)
        {
            preload_queue_.clear();
        }
        const auto flight = in_flight_.find(task.key);
        const bool keep_for_preload = !low_space && flight != in_flight_.end() && flight->second.preload_wanted;
        // Check for promotion and retire skipped work under the same lock as Request.
        if ((task.priority || low_space) && !HasWaitersLocked(task.key) && !keep_for_preload)
        {
            in_flight_.erase(task.key);
            waiters_.erase(task.key);
            return;
        }
    }

    auto source = reader_->Capture(task.key.path);
    if (!source)
    {
        Finish(task, {std::nullopt, source.Error().message, false});
        return;
    }
    auto bytes = reader_->Read(task.key.path);
    if (!bytes)
    {
        Finish(task, {std::nullopt, bytes.Error().message, false});
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    auto decoded = decode_(*bytes, task.key.target);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    bool priority;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!CurrentLocked(task))
        {
            return;
        }
        const auto flight = in_flight_.find(task.key);
        const bool keep_for_preload = flight != in_flight_.end() && flight->second.preload_wanted;
        priority = HasWaitersLocked(task.key);
        if (task.priority && !priority && !keep_for_preload)
        {
            // Navigation cancelled the last viewer. Do not evict a useful frame for this result.
            in_flight_.erase(task.key);
            waiters_.erase(task.key);
            return;
        }
        if (decoded)
        {
            ++stats_.decoded;
            stats_.decode_us += std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
            if (!task.priority)
            {
                ++stats_.preloaded;
            }
        }
    }
    if (!decoded)
    {
        Finish(task, {std::nullopt, decoded.Error().message, false});
        return;
    }

    const bool has_file_size = source->stamp.size >= 0;
    const auto file_size = has_file_size ? static_cast<std::uint64_t>(source->stamp.size) : 0ULL;
    StoredFrameHandle handle(*decoded);
    handle.has_file_size = has_file_size;
    handle.file_size = file_size;
    // Serialize capacity checks with writes, without holding the queue lock during disk I/O.
    std::unique_lock<std::mutex> spill(spill_mutex_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!CurrentLocked(task))
        {
            return;
        }
        // A foreground request may have joined this preload while a different worker was writing.
        priority = HasWaitersLocked(task.key);
    }
    const auto size = handle.byte_size;
    std::optional<StoredFrameHandle> stored;
    if (priority ? EnsureSpaceForPriority(task, size) : store_->HasSpaceFor(size))
    {
        auto result = store_->Store(*decoded);
        if (result)
        {
            stored = std::move(result).Value();
        }
    }

    // A replacement during decoding must never reach the viewer, including on memory-only fallback.
    const auto current = reader_->Capture(task.key.path);
    const bool unchanged = current && current->stamp == source->stamp;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!CurrentLocked(task) || !unchanged)
        {
            if (stored)
            {
                store_->Release(*stored);
            }
        }
        else if (stored)
        {
            priority = HasWaitersLocked(task.key);
            handle = std::move(*stored);
            handle.has_file_size = has_file_size;
            handle.file_size = file_size;
            lru_.push_back(task.key);
            entries_.emplace(task.key, CacheEntry{source->stamp, handle, std::prev(lru_.end())});
            cached_bytes_ += size;
        }
        else if (!priority)
        {
            // Stop speculative decoding after capacity or write failures.
            preload_queue_.clear();
        }
    }
    // Pin only the delivery copy. A later eviction may unlink the file before the UI consumes its callback.
    if (priority && handle.IsFileBacked())
    {
        auto lease = handle.MapReadOnly();
        if (lease)
        {
            handle.map = [pixels = std::move(lease).Value()] { return Result<PixelBufferLease>::Success(pixels); };
        }
        else
        {
            handle.memory_frame = *decoded;
        }
    }
    spill.unlock();
    if (!unchanged)
    {
        Finish(task, {std::nullopt, "The file changed or is no longer available. Reopen it before trying again.", false});
        return;
    }
    Finish(task, {CachedFrame(std::move(handle), std::move(source.Value().identity)), {}, false});
}

FrameCache::Statistics FrameCache::Snapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = stats_;
    result.frames = entries_.size();
    result.bytes = cached_bytes_;
    result.queued = preload_queue_.size();
    result.busy = active_workers_;

    std::map<std::pair<int, int>, TargetStatistics> by_target;
    auto entry_for = [&by_target](ImageSize target) -> TargetStatistics& {
        auto& item = by_target[{target.width, target.height}];
        item.target = target;
        return item;
    };
    for (const auto& [key, entry] : entries_)
    {
        auto& item = entry_for(key.target);
        ++item.frames;
        item.bytes += entry.handle.byte_size;
    }
    for (const auto& [key, _] : in_flight_)
    {
        if (entries_.find(key) == entries_.end())
        {
            ++entry_for(key.target).loading;
        }
    }
    for (const auto& [key, _] : failures_)
    {
        ++entry_for(key.target).failed;
    }
    for (const auto& task : priority_queue_)
    {
        ++entry_for(task.key.target).queued;
    }
    for (const auto& task : preload_queue_)
    {
        ++entry_for(task.key.target).queued;
    }
    result.targets.reserve(by_target.size());
    for (const auto& [_, item] : by_target)
    {
        result.targets.push_back(item);
    }
    return result;
}
