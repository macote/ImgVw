#include "PlatformFrameCache.h"

#include "ImageDecoder.h"
#include "ImageFile.h"

#include <algorithm>
#include <thread>

namespace
{
class FileReader final : public IFileReader
{
  public:
    Result<SourceFile> Capture(const PlatformPath& path) const override
    {
        ImageFile file(path.ToNativeString());
        struct stat st{};
        if (!file.Capture() || stat(file.path().c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        {
            return Result<SourceFile>::Failure(
                {ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "Select a local image file."});
        }
        FileStamp stamp{st.st_dev, st.st_ino, st.st_size, st.st_mtim.tv_sec, st.st_mtim.tv_nsec,
                        st.st_ctim.tv_sec, st.st_ctim.tv_nsec};
        return Result<SourceFile>::Success({stamp, std::move(file)});
    }

    Result<PixelBufferLease> Read(const PlatformPath& path) const override
    {
        g_autoptr(GError) error = nullptr;
        auto* mapping = g_mapped_file_new(path.ToNativeString().c_str(), false, &error);
        if (!mapping)
        {
            return Result<PixelBufferLease>::Failure(
                {ErrorDomain::FileSystem, ErrorCode::IoFailure, error->code, error->message});
        }
        std::shared_ptr<GMappedFile> owner(mapping, g_mapped_file_unref);
        const auto* data = reinterpret_cast<const std::uint8_t*>(g_mapped_file_get_contents(mapping));
        return Result<PixelBufferLease>::Success({{owner, data}, g_mapped_file_get_length(mapping)});
    }
};

class TaskExecutor final : public ITaskExecutor
{
  public:
    explicit TaskExecutor(std::size_t count) : count_(std::max<std::size_t>(1, count)) {}

    void Start(std::function<bool()> run_one) override
    {
        try
        {
            for (std::size_t i = 0; i < count_; ++i)
            {
                workers_.emplace_back([this, run_one] {
                    std::uint64_t seen = 0;
                    std::unique_lock<std::mutex> lock(mutex_);
                    for (;;)
                    {
                        cv_.wait(lock, [&] { return stopping_ || seen != generation_; });
                        if (stopping_)
                        {
                            return;
                        }
                        seen = generation_;
                        lock.unlock();
                        while (run_one())
                        {
                        }
                        lock.lock();
                    }
                });
            }
        }
        catch (...)
        {
            Stop();
            throw;
        }
    }

    void Wake() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++generation_;
        cv_.notify_all();
    }

    void Stop() override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
            cv_.notify_all();
        }
        for (auto& worker : workers_)
        {
            worker.join();
        }
    }

  private:
    std::size_t count_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::uint64_t generation_{};
    bool stopping_{};
    std::vector<std::thread> workers_;
};
} // namespace

PlatformFrameCache::PlatformFrameCache() : PlatformFrameCache(Options{}) {}

PlatformFrameCache::PlatformFrameCache(Options options)
    : PlatformFrameCache(options, std::make_shared<PixelStore>(options))
{
}

PlatformFrameCache::PlatformFrameCache(const Options& options, std::shared_ptr<PixelStore> pixels)
    : FrameCache(pixels, std::make_unique<FileReader>(),
                 std::make_unique<TaskExecutor>(options.worker_count),
                 [fallback = options.cmyk_fallback](const PixelBufferLease& bytes, ImageSize target) {
                     return DecodeImage(bytes.data(), bytes.size(), fallback, target);
                 }, options.worker_count),
      pixels_(std::move(pixels)), worker_count_(std::max<std::size_t>(1, options.worker_count))
{
}
