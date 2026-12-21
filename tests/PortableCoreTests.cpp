#include "AppCommand.h"
#include "AppController.h"
#include "Result.h"
#include "ExifOrientation.h"
#include "FrameCache.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgFileList.h"
#include "ImgResampler.h"
#include "SlideSequence.h"
#include "SlideShowStateMachine.h"

#include <cstdint>
#include <iostream>
#include <memory>
#include <set>
#include <vector>

namespace
{
int failures;

void Check(bool condition, const char* description)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << description << '\n';
        ++failures;
    }
}

PlatformPath Path(const std::string& ascii)
{
    return PlatformPath::NativeString(ascii.begin(), ascii.end());
}

class ManualExecutor final : public ITaskExecutor
{
  public:
    void Start(std::function<bool()> run_one) override
    {
        run_ = std::move(run_one);
    }

    void Wake() override {}
    void Stop() override {}

    void Drain()
    {
        while (run_())
        {
        }
    }

  private:
    std::function<bool()> run_;
};

class FakeReader final : public IFileReader
{
  public:
    FileStamp stamp{};
    mutable std::vector<PlatformPath> reads;

    Result<SourceFile> Capture(const PlatformPath& path) const override
    {
        return Result<SourceFile>::Success({stamp, path});
    }

    Result<PixelBufferLease> Read(const PlatformPath& path) const override
    {
        reads.push_back(path);
        return Result<PixelBufferLease>::Success({std::make_shared<std::uint8_t>(42), 1});
    }
};

class FakeStore final : public IPixelStore
{
  public:
    std::size_t capacity{8};
    std::size_t used{};
    bool fail{};

    bool HasSpaceFor(std::size_t bytes) const override
    {
        return used <= capacity && bytes <= capacity - used;
    }

    Result<StoredFrameHandle> Store(const ImageFrame& frame) override
    {
        if (fail)
        {
            return Result<StoredFrameHandle>::Failure({ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "write"});
        }
        StoredFrameHandle handle(frame);
        used += handle.byte_size;
        handle.memory_frame.reset();
        handle.map = [pixels = frame.pixels()] {
            return Result<PixelBufferLease>::Success({{pixels, pixels->data()}, pixels->size()});
        };
        return Result<StoredFrameHandle>::Success(std::move(handle));
    }

    bool Available(const StoredFrameHandle&) const override
    {
        return true;
    }

    void Release(const StoredFrameHandle& handle) override
    {
        used -= handle.byte_size;
    }
};

void TestFrameCache()
{
    auto store = std::make_shared<FakeStore>();
    auto reader = std::make_unique<FakeReader>();
    auto executor = std::make_unique<ManualExecutor>();
    auto& files = *reader;
    auto& workers = *executor;
    std::function<void()> during_decode;
    FrameCache cache(store, std::move(reader), std::move(executor), [&](const PixelBufferLease& bytes, ImageSize) {
        if (auto hook = std::exchange(during_decode, {}))
        {
            hook();
        }
        auto pixels = std::make_shared<ImageFrame::PixelBuffer>(4, bytes.data()[0]);
        return Result<ImageFrame>::Success(
            *ImageFrame::Create(1, 1, 4, PixelFormat::Rgba8, RowOrder::TopDown, pixels));
    });
    const auto a = Path("a");
    const auto b = Path("b");
    const auto c = Path("c");
    const ImageSize size{1, 1};
    int delivered = 0;
    auto receive = [&](FrameCache::LoadResult result) {
        Check(result.frame && result.frame->MapReadOnly()->data()[0] == 42, "decoded pixels reach each waiter");
        ++delivered;
    };

    cache.SetPreloadQueue({{a, size}, {a, size}, {b, size}});
    cache.Request(b, size, {}, receive);
    cache.Request(b, size, {}, receive);
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    cache.Request(b, size, cancelled, receive);
    cancelled->store(true);
    during_decode = [&] { cache.Request(b, size, {}, receive); };
    workers.Drain();
    Check(files.reads == std::vector<PlatformPath>{b, a} && delivered == 3,
          "priority, deduplication, in-flight fan-out and cancellation");
    Check(cache.Snapshot().preloaded == 1 && cache.CachedBytes() == 8, "preload accounting");
    cache.Request(b, size, {}, receive);
    Check(delivered == 4 && files.reads.size() == 2, "synchronous hit refreshes recency");
    cache.Request(c, size, {}, receive);
    workers.Drain();
    Check(!cache.Lookup(a, size) && cache.Lookup(b, size) && cache.Lookup(c, size), "evict least recently used");
    ++files.stamp.mtime_nsec;
    Check(!cache.Lookup(b, size) && store->used == 4, "freshness check releases stale pixels");

    cache.Clear();
    store->capacity = 0;
    const auto before = files.reads.size();
    cache.SetPreloadQueue({{a, size}, {b, size}});
    workers.Drain();
    Check(files.reads.size() == before && cache.Snapshot().queued == 0, "low space pauses background reads");
    for (bool fail : {false, true})
    {
        store->fail = fail;
        store->capacity = fail ? 8 : 0;
        bool fallback = false;
        cache.Request(a, size, {}, [&](FrameCache::LoadResult result) {
            fallback = result.frame && !result.frame->IsFileBacked() && result.frame->MapReadOnly()->size() == 4;
        });
        workers.Drain();
        Check(fallback && cache.CachedCount() == 0, "low space and failed writes use memory");
    }

    store->fail = false;
    for (bool clear : {false, true})
    {
        delivered = 0;
        cache.Request(a, size, {}, receive);
        during_decode = [&] {
            if (clear)
            {
                cache.Clear();
            }
            else
            {
                cache.Remove(a);
            }
            cache.Request(a, size, {}, receive);
        };
        workers.Drain();
        Check(delivered == 1 && cache.CachedCount() == 1 && store->used == 4,
              "invalidated flight cannot serve the new generation or repopulate stale entries");
        cache.Clear();
    }
    cache.SetPreloadQueue({{a, size}});
    during_decode = [&] { cache.Request(a, size, {}, receive); };
    workers.Drain();
    Check(delivered == 2 && cache.CachedCount() == 1, "foreground request joins an active preload");
}

class FakeUi final : public IUiDispatcher, public IFileSystem, public ITimer, public IFileOperations
{
  public:
    std::function<void(ScanResult)> scanned;
    std::function<void(Result<void>)> removed;
    std::function<void()> timer;
    std::vector<std::function<void()>> pending;
    PlatformPath removal;
    PlatformPath root;
    unsigned interval{};
    bool permanent{};
    bool recursive{};

    void Scan(const PlatformPath& path, bool recurse, std::function<void(ScanResult)> complete) override
    {
        root = path;
        recursive = recurse;
        scanned = std::move(complete);
    }

    void CancelScan() override
    {
        scanned = {};
    }

    void Complete(std::initializer_list<PlatformPath> paths)
    {
        auto files = std::make_shared<ImgFileList>(7);
        for (const auto& path : paths)
        {
            files->Add(path);
        }
        std::exchange(scanned, {})(ScanResult::Success(files));
    }

    void Remove(std::size_t, const std::any& identity, bool erase, std::function<void(Result<void>)> complete) override
    {
        removal = std::any_cast<PlatformPath>(identity);
        permanent = erase;
        removed = std::move(complete);
    }

    void Arm(unsigned milliseconds, std::function<void()> action) override
    {
        interval = milliseconds;
        timer = std::move(action);
    }

    void Cancel() override
    {
        timer = {};
    }

    void Post(std::function<void()> action) override
    {
        pending.push_back(std::move(action));
    }

    void Flush()
    {
        for (auto& action : std::exchange(pending, {}))
        {
            action();
        }
    }
};

void TestController()
{
    auto ui = std::make_shared<FakeUi>();
    auto store = std::make_shared<FakeStore>();
    store->capacity = 64;
    auto executor = std::make_unique<ManualExecutor>();
    auto& workers = *executor;
    FrameCache cache(store, std::make_unique<FakeReader>(), std::move(executor),
                     [](const PixelBufferLease&, ImageSize) {
                         auto pixels = std::make_shared<ImageFrame::PixelBuffer>(4, 42);
                         return Result<ImageFrame>::Success(
                             *ImageFrame::Create(1, 1, 4, PixelFormat::Rgba8, RowOrder::TopDown, pixels));
                     });
    std::shared_ptr<const AppViewState> view;
    AppController::Services services{
        *ui, *ui, *ui, ui, [&]() -> FrameCache& { return cache; },
        [](std::size_t) { return ImageSize{100, 100}; },
        [&](auto snapshot) { view = std::move(snapshot); }};
    auto controller = std::make_shared<AppController>(std::move(services), 1000);
    const auto a = Path("/dir/a");
    const auto b = Path("/dir/b");
    const auto c = Path("/dir/sub/c");
    controller->Open(c);
    ui->scanned(IFileSystem::ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::NotFound, 0, "empty"}));
    Check(view->screens[0].state == ScreenState::Error && !view->screens[0].removable &&
              view->screens[0].error == "empty",
          "failed scan publishes a non-removable error view");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    auto stale = ui->scanned;
    controller->Open(a);
    stale(IFileSystem::ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::Cancelled, 0, "old scan"}));
    Check(view->scanning && view->opened_path == a && view->scan_error.empty(), "stale scan cannot replace a new open");
    ui->Complete({a, b});
    auto loading = view;
    workers.Drain();
    Check(view->screens[0].state == ScreenState::Loading, "worker delivery waits for UI dispatch");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    controller->Dispatch(AppCommand::Next);
    ui->Flush();
    Check(view->screens[0].current_path == b && view->screens[0].removable && view->can_previous && !view->can_next,
          "delayed delivery cannot overwrite a newer selection");
    Check(ui->recursive && loading->screens[0].state == ScreenState::Loading, "F9 preserves earlier snapshots");
    ui->Complete({a, b, c});
    Check(view->sequential.position == 2 && view->sequential.total == 3 && view->can_next,
          "recursive completion retains navigation made during scan");

    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 0, 2);
    Check(view->multi && view->screens[1].current_path == c && !ui->timer, "timer waits for every display");
    workers.Drain();
    ui->Flush();
    Check(ui->timer && ui->interval == 1000, "all displays ready starts countdown");
    auto stale_timer = ui->timer;
    controller->Pause(true);
    stale_timer();
    Check(!ui->timer && view->screens[0].current_path == b, "menu pause invalidates stale ticks");
    controller->Pause(false);
    controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    Check(ui->interval == 875, "speed changes reschedule the timer");
    std::exchange(ui->timer, {})();
    Check(view->screens[0].current_path == a && view->screens[1].current_path == c, "first tick advances primary");
    controller->Dispatch(AppCommand::DeletePermanently, 1);
    Check(ui->permanent && ui->removal == c && !ui->timer, "permanent removal targets the selected screen identity");
    ui->removed(Result<void>::Failure({ErrorDomain::FileSystem, ErrorCode::Cancelled, 0, "cancel"}));
    Check(ui->timer && view->multi && !view->removing, "cancelled deletion resumes playback");
    controller->Dispatch(AppCommand::DeleteToTrash, 1);
    ui->removed(Result<void>::Success());
    Check(!ui->permanent && !view->multi && view->screens.size() == 1 && view->screens[0].current_path == b,
          "removing the last entry selects its predecessor and stops multi-monitor mode");

    controller->Dispatch(AppCommand::ToggleMultiMonitorRandomSlideshow, 0, 2);
    const auto first = view->screens[0].current_path;
    const auto second = view->screens[1].current_path;
    std::exchange(ui->timer, {})();
    Check(first != second && view->screens[0].current_path == second && view->screens[1].current_path == first,
          "two images rotate together across two screens");
    controller->ProfileChanged();
    Check(!ui->timer && view->screens[0].state == ScreenState::Loading &&
              view->screens[1].state == ScreenState::Loading,
          "profile change invalidates every display");
    workers.Drain();
    ui->Flush();
    controller->Dispatch(AppCommand::StopSlideshow);
    controller->Open(a);
    ui->Complete({a});
    workers.Drain();
    ui->Flush();
    controller->Dispatch(AppCommand::BrowseSubfolders);
    controller->Dispatch(AppCommand::DeleteToTrash);
    ui->removed(Result<void>::Success());
    Check(!view->close_requested && view->scanning && ui->root == Path("/dir") && ui->recursive,
          "deleting the opened image restarts the pending recursive scan at its parent");
    ui->Complete({c});
    workers.Drain();
    ui->Flush();
    controller->Dispatch(AppCommand::DeleteToTrash);
    ui->removed(Result<void>::Success());
    Check(view->close_requested, "last removal closes a session with no pending scan");

    controller->Open(b);
    ui->Complete({b, c});
    workers.Drain();
    controller->Dispatch(AppCommand::BrowseSubfolders);
    auto generation = view->generation;
    controller->Shutdown();
    ui->Flush();
    Check(!ui->timer && !ui->scanned && generation == view->generation, "shutdown suppresses queued UI delivery");
}

void TestPortableContracts()
{
    const AppError error{ErrorDomain::Decoder, ErrorCode::DecodeFailed, 1LL << 40, "decode failed"};
    const auto failed = Result<int>::Failure(error);
    Check(!failed && failed.Error().domain == ErrorDomain::Decoder && failed.Error().code == ErrorCode::DecodeFailed &&
              failed.Error().native_code == (1LL << 40) && failed.Error().message == "decode failed",
          "portable errors preserve diagnostics");
    auto result = Result<std::unique_ptr<int>>::Success(std::make_unique<int>(7));
    Check(result && *result.Value() == 7, "results support move-only values");
    Check(Result<void>::Success() && !Result<void>::Failure(error), "void results represent success and failure");

    const auto path = Path("/images/A.jpg");
    Check(path.Filename() == Path("A.jpg") && path.Parent() == Path("/images") && path.Extension() == Path(".jpg"),
          "path components preserve case");
    Check(Path("/a").Parent() == Path("/") && Path(".hidden").Extension().Empty(), "root and dotfile handling");
    Check(path < Path("/images/a.jpg") && Path("/images/a.jpg") < Path("/images/B.jpg") &&
              Path("/images/z.jpg") < Path("/images/a/child.jpg"),
          "case ties preserve identity and parent files precede children");
#ifdef _WIN32
    Check(PlatformPath(L"C:\\photo.jpg").Parent() == L"C:\\", "drive root retains separator");
#else
    const PlatformPath raw("/a\\b\xff.jpg");
    Check(raw.Filename() == "a\\b\xff.jpg" && raw.DisplayUtf8() == "/a\\b\xef\xbf\xbd.jpg" &&
              raw.ToNativeString() == "/a\\b\xff.jpg",
          "invalid bytes and backslashes survive display conversion");
    const std::string utf8 = "\xc3\xa9\xf0\x9f\x8c\x8d";
    Check(PlatformPath::FromNative(utf8).DisplayUtf8() == utf8, "valid UTF-8 survives display conversion");
#endif
    Check(AppCommand::Next != AppCommand::Previous, "application commands are distinct");
}

void TestImageGeometry()
{
    ImageSize result;
    Check(CalculateFitWithoutUpscaling({4000, 3000}, {800, 800}, &result), "fit accepts valid sizes");
    Check(result.width == 800 && result.height == 600, "fit preserves aspect ratio");
    Check(CalculateFitWithoutUpscaling({320, 200}, {800, 600}, &result), "fit accepts smaller images");
    Check(result.width == 320 && result.height == 200, "fit does not upscale");
    Check(!CalculateFitWithoutUpscaling({0, 200}, {800, 600}, &result), "fit rejects an invalid source");

    std::size_t stride{};
    Check(CalculatePackedStride(3, 3, 4, &stride) && stride == 12, "stride applies alignment");
    Check(CalculatePackedStride(4, 4, 1, &stride) && stride == 16, "stride supports packed RGBA");
    Check(!CalculatePackedStride(0, 4, 1, &stride), "stride rejects invalid dimensions");
}

void TestImageFrame()
{
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(24, 0x7f);
    auto frame = ImageFrame::Create(3, 2, 12, PixelFormat::Bgr8, RowOrder::BottomUp, pixels);
    Check(frame.has_value(), "frame accepts a valid padded buffer");
    Check(frame && frame->width() == 3 && frame->height() == 2, "frame preserves dimensions");
    Check(frame && frame->pixels()->data() == pixels->data(), "frame shares immutable pixel ownership");

    Check(!ImageFrame::Create(3, 2, 8, PixelFormat::Bgr8, RowOrder::TopDown, pixels), "frame rejects a short stride");
    auto short_pixels = std::make_shared<ImageFrame::PixelBuffer>(15);
    Check(!ImageFrame::Create(2, 2, 8, PixelFormat::Rgba8, RowOrder::TopDown, short_pixels),
          "frame rejects a short pixel buffer");
}

void TestFileList()
{
    ImgFileList files(7);
    Check(files.PreloadPaths().empty(), "empty list has no preloads");
    files.Add(Path("b.jpg"));
    Check(files.PreloadPaths().empty(), "single image is never its own preload");
    files.Add(Path("a.jpg"));
    files.Add(Path("c.jpg"));
    Check(files.CurrentPath() == Path("a.jpg"), "navigation uses stable ordering");

    Check(files.PreloadPaths() == std::vector<PlatformPath>{Path("b.jpg"), Path("c.jpg")},
          "preloads wrap from the first image");
    std::set<PlatformPath> visited;
    for (int index = 0; index < 3; ++index)
    {
        Check(files.MoveToRandom(), "random navigation succeeds");
        visited.insert(files.CurrentPath());
    }
    Check(visited.size() == 3, "random navigation visits each item");
}

void TestExifOrientation()
{
    const unsigned char exif[] = {'E', 'x', 'i',  'f',  0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0,
                                  1,   0,   0x12, 0x01, 3, 0, 1,   0,   0,  0, 6, 0, 0, 0};
    Check(exif::GetOrientation(exif, sizeof(exif)) == 6, "EXIF parser reads orientation");
}

void TestSlideShow()
{
    for (unsigned int value : {0U, 124U, 126U, 10001U, 0xffffffffU})
    {
        Check(SlideShowStateMachine(value).interval() == 1750, "invalid saved interval uses default");
    }
    for (unsigned int value : {125U, 1625U, 10000U})
    {
        Check(SlideShowStateMachine(value).interval() == value, "valid saved interval restored");
    }
    SlideShowStateMachine show;
    Check(show.OnTimer() == SlideShowNavigation::None, "stopped slideshow ignores timers");
    Check(show.IncreaseSpeed() && show.interval() == 1625, "faster playback shortens the interval by 125 ms");
    Check(show.DecreaseSpeed() && show.interval() == 1750, "slower playback lengthens the interval by 125 ms");
    show.Start(SlideShowMode::Sequential);
    show.SetInterval(250);
    Check(show.IncreaseSpeed() && !show.IncreaseSpeed() && show.interval() == 125, "minimum slideshow interval");
    show.OnDisplaySelection(true, false);
    Check(show.OnTimer() == SlideShowNavigation::None, "slideshow waits for decoding");
    Check(show.OnImageReady() && show.OnTimer() == SlideShowNavigation::Sequential, "ready slide advances in order");

    ImgFileList files(42);
    files.Add(Path("a"));
    files.Add(Path("b"));
    files.Add(Path("c"));
    files.MoveToLast();
    Check((files.MoveToNext() || files.MoveToFirst()) && files.CurrentPath() == Path("a"), "sequential playback wraps");
    show.Start(SlideShowMode::Random);
    Check(show.interval() == 125, "switching modes preserves speed");
    show.SetInterval(9875);
    Check(show.DecreaseSpeed() && !show.DecreaseSpeed() && show.interval() == 10000, "maximum slideshow interval");
    Check(show.OnTimer() == SlideShowNavigation::Random, "switch to shuffled playback");
    files.BeginRandomCycle();
    std::set<PlatformPath> seen{files.CurrentPath()};
    for (std::size_t i = 1; i < files.Size(); ++i)
    {
        Check(files.MoveToRandom() && seen.insert(files.CurrentPath()).second, "each slide appears once per cycle");
    }
    const auto last = files.CurrentPath();
    Check(files.MoveToRandom() && files.CurrentPath() != last, "cycle boundary avoids repeats");
    show.Stop();
    Check(show.OnTimer() == SlideShowNavigation::None, "stopping cancels playback");
}

void TestMultiMonitorSlides()
{
    ImgFileList files(42);
    files.Add(Path("a"));
    files.Add(Path("b"));
    SlideSequence slides;
    slides.Start(files, 2);
    Check(slides.Select(files, 1, false) && files.CurrentPath() == Path("b"), "second monitor starts with next image");
    slides.Restore(files);
    Check(files.CurrentPath() == Path("a"), "secondary display preserves primary selection");
    slides.Rotate(files);
    Check(slides.Path(0) == Path("b") && slides.Path(1) == Path("a"), "two images swap on two monitors");

    files.Add(Path("c"));
    slides.Start(files, 2);
    slides.Select(files, 1, false);
    slides.Restore(files);
    Check(slides.NextTarget() == 0 && slides.Select(files, 0, false) && files.CurrentPath() == Path("c"),
          "primary advances past the secondary image");
    Check(slides.NextTarget() == 1 && slides.Select(files, 1, false) && files.CurrentPath() == Path("a"),
          "secondary wraps to the first image");
    slides.Restore(files);
    Check(slides.NextTarget() == 0 && files.CurrentPath() == Path("c"), "round robin returns to primary");

    files.Add(Path("d"));
    files.BeginRandomCycle();
    slides.Start(files, 3);
    for (std::size_t i = 1; i <= 30; ++i)
    {
        const auto index = i % 3;
        const auto previous = slides.Path(index);
        Check(slides.Select(files, index, true), "random selection succeeds across shuffle cycles");
        Check(slides.Path(index) != previous, "target receives a new slide");
        slides.Restore(files);
        Check(std::set<PlatformPath>{slides.Path(0), slides.Path(1), slides.Path(2)}.size() == 3,
              "random playback excludes visible images");
    }
}

void TestResampler()
{
    const std::uint8_t source[] = {255, 0, 0, 255, 0, 0, 255, 0};
    ImgResampler::Result result;
    Check(ImgResampler::DownscaleRgba8(source, sizeof(source), 2, 1, 1, 1, ImgResampler::AlphaMode::Straight, &result),
          "resampler downscales RGBA");
    Check(result.pixels == std::vector<std::uint8_t>({128, 0, 0, 128}), "resampler filters premultiplied color");
}
} // namespace

int main()
{
    TestPortableContracts();
    TestImageGeometry();
    TestImageFrame();
    TestFileList();
    TestFrameCache();
    TestController();
    TestExifOrientation();
    TestSlideShow();
    TestMultiMonitorSlides();
    TestResampler();

    if (failures != 0)
    {
        std::cerr << failures << " portable core assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All portable core tests passed.\n";
    return 0;
}
