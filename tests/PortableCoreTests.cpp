#include "AppCommand.h"
#include "AppController.h"
#include "CachePolicy.h"
#include "CursorIdlePolicy.h"
#include "Result.h"
#include "ExifOrientation.h"
#include "FrameCache.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImageExtensions.h"
#include "ImageSignature.h"
#include "ImgFileList.h"
#include "ImgResampler.h"
#include "OverlayStatistics.h"
#include "RasterFormat.h"
#include "SlideSequence.h"
#include "SlideShowStateMachine.h"

#include <algorithm>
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
    mutable int captures{};
    PlatformPath unreadable;

    Result<SourceFile> Capture(const PlatformPath& path) const override
    {
        ++captures;
        return Result<SourceFile>::Success({stamp, path});
    }

    Result<PixelBufferLease> Read(const PlatformPath& path) const override
    {
        reads.push_back(path);
        if (path == unreadable)
        {
            return Result<PixelBufferLease>::Failure({ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "read"});
        }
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
    Check(files.captures == 0, "cold misses do not stat files on the caller thread");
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
    for (auto capacity : {0U, 8U})
    {
        store->capacity = capacity;
        bool rejected = false;
        cache.Request(a, size, {}, [&](FrameCache::LoadResult result) {
            rejected = !result.frame && !result.error.empty();
        });
        during_decode = [&] { ++files.stamp.ino; };
        workers.Drain();
        Check(rejected && cache.CachedCount() == 0 && store->used == 0,
              "source replacement during decode rejects both disk and memory results");
    }
    cache.Clear();
    auto abandoned = std::make_shared<std::atomic<bool>>(false);
    cache.Request(a, size, abandoned, receive);
    during_decode = [&] { abandoned->store(true); };
    workers.Drain();
    Check(cache.CachedCount() == 0 && store->used == 0, "abandoned foreground decode skips disk writes");
    const auto before_failure = files.reads.size();
    store->fail = true;
    cache.SetPreloadQueue({{a, size}, {b, size}});
    workers.Drain();
    Check(files.reads.size() == before_failure + 1, "a failed cache write stops speculative reads");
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

    cache.Clear();
    const auto previous_failures = cache.Snapshot().failed;
    files.unreadable = a;
    const ImageSize large{2, 2};
    cache.SetPreloadQueue({{a, size}, {a, large}});
    workers.Drain();
    const auto failed = cache.Snapshot();
    Check(failed.failed == previous_failures + 2 && failed.targets.size() == 2 && failed.targets[0].failed == 1 &&
              failed.targets[1].failed == 1 && !failed.frames && !failed.busy,
          "read failures are tracked by resolution even before decoding");
    files.unreadable = {};
    cache.SetPreloadQueue({{a, size}, {a, large}});
    Check(cache.Snapshot().queued == 0, "navigation does not repeatedly preload failed files");
    cache.Request(a, size, {}, receive);
    const auto retry = cache.Snapshot();
    Check(retry.targets[0].queued == 1 && !retry.targets[0].failed, "a retry replaces the failed state");
    workers.Drain();
    const auto recovered = cache.Snapshot();
    Check(recovered.targets[0].frames == 1 && recovered.targets[1].failed == 1 && recovered.failed == failed.failed,
          "successful retry clears only that target and retains cumulative failures");
    cache.Remove(a);
    Check(cache.Snapshot().targets.empty(), "removing a file clears all of its diagnostic rows");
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

    std::vector<PlatformPath> subfolders;

    void Scan(ScanRequest request, Receive receive) override
    {
        root = request.path;
        recursive = request.recursive;
        subfolders = std::move(request.subfolders);
        scanned = std::move(receive);
    }

    void CancelScan() override
    {
        scanned = {};
    }

    void Batch(std::vector<PlatformPath> paths)
    {
        scanned(ScanResult::Success({std::move(paths), {}, false, false}));
    }

    void Complete(std::initializer_list<PlatformPath> paths, bool has_subfolders = false, bool partial = false)
    {
        ScanBatch batch{paths, {}, true, partial};
        if (has_subfolders)
        {
            batch.subfolders.push_back(Path("/dir/sub"));
        }
        std::exchange(scanned, {})(ScanResult::Success(std::move(batch)));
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
    auto reader = std::make_unique<FakeReader>();
    reader->unreadable = Path("/dir/bad");
    FrameCache cache(store, std::move(reader), std::move(executor),
                     [](const PixelBufferLease&, ImageSize) {
                         auto pixels = std::make_shared<ImageFrame::PixelBuffer>(4, 42);
                         return Result<ImageFrame>::Success(
                             *ImageFrame::Create(1, 1, 4, PixelFormat::Rgba8, RowOrder::TopDown, pixels));
                     });
    std::shared_ptr<const AppViewState> view;
    ImageSize secondary{100, 100};
    AppController::Services services{
        *ui, *ui, *ui, ui, [&]() -> FrameCache& { return cache; },
        [&](std::size_t i) { return i ? secondary : ImageSize{100, 100}; },
        [&](auto snapshot) { view = std::move(snapshot); }};
    auto controller = std::make_shared<AppController>(std::move(services), 1000);
    const auto a = Path("/dir/a");
    const auto b = Path("/dir/b");
    const auto c = Path("/dir/sub/c");
    Check(controller->Snapshot()->slideshow.interval() == 1000, "welcome screen uses the saved interval");
    Check(!controller->Dispatch(AppCommand::ToggleCurrentPath), "Space stays available to the welcome buttons");
    InfoOverlayVisibility overlay;
    Check(overlay.ToggleFilename(false) && !overlay.filename_visible(true), "diagnostics take precedence");
    overlay.OnStatsRequested(true);
    Check(!overlay.filename_visible(false) && !overlay.ToggleFilename(true), "diagnostics clear the path toggle");
    controller->Dispatch(AppCommand::DecreaseSlideshowSpeed);
    Check(view->slideshow.interval() == 1125 && !ui->timer, "F8 adjusts speed without starting playback");
    controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    controller->Open(Path("/dir"));
    ui->Batch({b});
    controller->Dispatch(AppCommand::ToggleSlideshow);
    Check(view->slideshow.waiting_for_image() && !ui->timer, "F3 waits for the first decode");
    controller->Dispatch(AppCommand::ToggleCurrentPath);
    Check(view->overlay.filename_visible(false) && !ui->timer, "Space during loading does not start a timer");
    workers.Drain();
    ui->Flush();
    Check(view->slideshow.running() && !ui->timer, "one slide stays selected without polling");
    ui->Batch({a});
    Check(ui->timer && view->screens[0].current_path == b, "discovery arms playback without replacing the first slide");
    auto tick = [&] {
        Check(static_cast<bool>(ui->timer), "a slide timer is armed");
        std::exchange(ui->timer, {})();
        workers.Drain();
        ui->Flush();
    };
    tick();
    Check(view->screens[0].current_path == a, "F3 wraps from the last image");
    Check(view->overlay.filename_visible(false) && view->screens[0].display_path == a.DisplayUtf8(),
          "the persistent path follows sequential navigation");
    auto sequential_tick = ui->timer;
    controller->Dispatch(AppCommand::ToggleRandomSlideshow);
    sequential_tick();
    Check(view->slideshow.random() && view->random.position == 1 && view->screens[0].current_path == a,
          "F4 starts at the selected image and invalidates the old F3 timer");
    ui->Complete({c});
    tick();
    const auto middle = view->screens[0].current_path;
    tick();
    Check(middle != a && view->screens[0].current_path != middle && view->screens[0].current_path != a,
          "F4 includes late arrivals once per cycle");
    controller->Dispatch(view->can_previous ? AppCommand::Previous : AppCommand::Next);
    const auto manual = view->screens[0].current_path;
    Check(view->random.position == 1, "manual navigation starts a new shuffle from the chosen slide");
    workers.Drain();
    ui->Flush();
    tick();
    Check(view->screens[0].current_path != manual, "random advance does not replay the manual selection");
    controller->Dispatch(AppCommand::ToggleRandomSlideshow);
    Check(!view->slideshow.running() && !ui->timer, "a second F4 stops playback");
    Check(view->overlay.filename_visible(false), "changing playback mode keeps the path enabled");
    controller->Dispatch(AppCommand::DismissPathForDiagnostics);
    controller->Dispatch(AppCommand::DismissPathForDiagnostics);
    Check(!view->overlay.filename_visible(false), "repeated diagnostic requests never toggle the path back on");
    controller->Dispatch(AppCommand::ToggleSlideshow);
    controller->Dispatch(AppCommand::ToggleSlideshow);
    Check(!view->slideshow.running() && !ui->timer, "a second F3 stops playback");

    controller->Open(a);
    ui->Complete({a, Path("/dir/bad"), c});
    controller->Dispatch(AppCommand::ToggleSlideshow);
    workers.Drain();
    ui->Flush();
    tick();
    Check(view->screens[0].state == ScreenState::Error && ui->timer, "a failed slide gets a countdown");
    tick();
    Check(view->screens[0].current_path == c && view->screens[0].state == ScreenState::Ready,
          "playback continues past an unreadable slide");

    controller->Open(b);
    ui->Batch({b});
    workers.Drain();
    ui->Flush();
    Check(view->scanning && view->screens[0].state == ScreenState::Ready && view->screens[0].current_path == b,
          "an explicitly opened image can be displayed before enumeration finishes");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    controller->Dispatch(AppCommand::BrowseSubfolders);
    Check(!ui->recursive && !view->can_search_subfolders, "F9 during the flat scan queues one search");
    ui->Batch({b, a});
    Check(view->sequential.total == 2 && view->sequential.position == 2 && view->screens[0].current_path == b,
          "later siblings deduplicate and preserve the explicitly opened image");
    ui->Complete({}, true);
    Check(ui->recursive && ui->subfolders == std::vector<PlatformPath>{Path("/dir/sub")},
          "queued F9 starts from cached directories");
    controller->Dispatch(AppCommand::Previous);
    ui->Batch({c});
    Check(view->scanning && view->sequential.total == 3 && view->screens[0].current_path == a,
          "recursive matches are navigable before completion without moving the selection");
    controller->Dispatch(AppCommand::Last);
    ui->Complete({}, false, true);
    Check(!view->scan_error.empty() && view->sequential.total == 3 && view->screens[0].current_path == c,
          "partial scans preserve readable files and the latest selection");
    workers.Drain();
    ui->Flush();
    controller->Open(c);
    ui->scanned(IFileSystem::ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::NotFound, 0, "empty"}));
    Check(view->screens[0].state == ScreenState::Error && !view->screens[0].removable &&
              view->screens[0].error == "empty",
          "failed scan publishes a non-removable error view");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    Check(!view->scanning && !view->can_search_subfolders, "scan errors do not offer a recursive search");
    Check(!controller->Dispatch(AppCommand::ToggleCurrentPath), "a failed folder scan has no path to toggle");
    controller->Open(c);
    ui->Complete({});
    Check(view->screens[0].state == ScreenState::NoImages && !view->can_search_subfolders &&
              view->scan_error.empty(), "empty leaf is not a scan error");
    controller->Open(c);
    ui->Complete({}, true);
    Check(view->can_search_subfolders, "empty parent offers search");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    Check(view->scanning && view->recursive && !view->can_search_subfolders, "search cannot be started twice");
    ui->Complete({}, true);
    Check(view->screens[0].state == ScreenState::NoImages && view->recursive && !view->can_search_subfolders,
          "exhausted recursive search does not offer another search");
    controller->Open(c);
    ui->Complete({}, true);
    controller->Dispatch(AppCommand::BrowseSubfolders);
    auto stale = ui->scanned;
    controller->Open(a);
    stale(IFileSystem::ScanResult::Success({{c}, {}, false, false}));
    Check(!view->sequential.total, "stale progress batches cannot populate a new folder");
    stale(IFileSystem::ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::Cancelled, 0, "old scan"}));
    Check(view->scanning && view->opened_path == a && view->scan_error.empty(), "stale scan cannot replace a new open");
    ui->Complete({a, b}, true);
    auto loading = view;
    workers.Drain();
    Check(view->screens[0].state == ScreenState::Loading, "worker delivery waits for UI dispatch");
    controller->Dispatch(AppCommand::BrowseSubfolders);
    controller->Dispatch(AppCommand::Next);
    ui->Flush();
    Check(view->screens[0].current_path == b && view->screens[0].removable && view->can_previous && !view->can_next,
          "delayed delivery cannot overwrite a newer selection");
    Check(ui->recursive && loading->screens[0].state == ScreenState::Loading, "F9 preserves earlier snapshots");
    ui->Complete({c});
    Check(view->sequential.position == 2 && view->sequential.total == 3 && view->can_next,
          "recursive completion retains navigation made during scan");

    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 0, 1);
    Check(!view->multi && !view->slideshow.running(), "F5 with one monitor leaves playback unchanged");
    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 0, 2);
    Check(view->multi && view->screens[1].current_path == c && !ui->timer, "timer waits for every display");
    Check(controller->FolderProgress(0).position == 2 && controller->FolderProgress(1).position == 3 &&
              controller->SlideProgress().position == 3,
          "diagnostics distinguish each display's position from the shared sequential cursor");
    const auto original = view;
    secondary = {1920, 1080};
    controller->RefreshTargets();
    Check(view->multi && view->screens[0].generation == original->screens[0].generation &&
              view->screens[1].generation != original->screens[1].generation &&
              view->screens[1].target.width == 1920 && view->screens[1].current_path == c,
          "a resolution change replaces only the affected in-flight slide");
    const auto resized = view;
    controller->RefreshTargets();
    Check(view == resized, "unchanged physical dimensions keep the same requests");
    controller->Dispatch(AppCommand::DecreaseSlideshowSpeed, 1);
    Check(!ui->timer && view->slideshow.interval() == 1125, "F8 during loading waits for every display");
    workers.Drain();
    ui->Flush();
    Check(ui->timer && ui->interval == 1125, "all displays ready starts countdown at the adjusted speed");
    Check(cache.Lookup(a, secondary) && cache.Lookup(b, secondary) && cache.Lookup(c, secondary),
          "a new resolution populates the entire folder, including the primary selection");
    secondary = {1280, 720};
    controller->RefreshTargets();
    workers.Drain();
    ui->Flush();
    Check(cache.Lookup(a, secondary) && cache.Lookup(b, secondary) && cache.Lookup(c, secondary),
          "a second resolution gets its own cache entries");
    secondary = {1920, 1080};
    controller->RefreshTargets();
    Check(ui->timer && view->screens[1].state == ScreenState::Ready && cache.Lookup(a, secondary) &&
              cache.Lookup(b, secondary) && cache.Lookup(c, {1280, 720}),
          "returning to a previous resolution immediately reuses the retained frames");
    secondary = {100, 100};
    controller->RefreshTargets();
    controller->Dispatch(AppCommand::ToggleCurrentPath, 1);
    Check(view->overlay.filename_visible(false) && view->screens[0].display_path == b.DisplayUtf8() &&
              view->screens[1].display_path == c.DisplayUtf8(),
          "Space on a secondary enables the correct path on each display");
    controller->Dispatch(AppCommand::ToggleCurrentPath);
    Check(!view->overlay.filename_visible(false), "Space on the owner turns off all paths");
    auto stale_timer = ui->timer;
    controller->Pause(true);
    stale_timer();
    Check(!ui->timer && view->screens[0].current_path == b, "menu pause invalidates stale ticks");
    controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    Check(!ui->timer && view->slideshow.interval() == 1000, "changing speed while paused leaves the timer off");
    controller->Pause(false);
    Check(ui->timer && ui->interval == 1000, "resuming uses the adjusted interval");
    controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    Check(ui->interval == 875, "speed changes reschedule the timer");
    auto before_change = ui->timer;
    controller->Dispatch(AppCommand::DecreaseSlideshowSpeed, 1);
    before_change();
    Check(ui->interval == 1000 && view->screens[0].current_path == b,
          "F8 on a secondary replaces the shared timer and invalidates the old tick");
    for (int i = 0; i < 7; ++i)
    {
        controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    }
    auto at_limit = view;
    auto original_tick = ui->timer;
    controller->Dispatch(AppCommand::IncreaseSlideshowSpeed);
    Check(view == at_limit && ui->interval == 125, "holding F7 at the limit does not restart playback");
    original_tick();
    Check(view->screens[0].current_path == a && view->screens[1].current_path == c, "first tick advances primary");
    controller->Dispatch(AppCommand::DeletePermanently, 1);
    Check(ui->permanent && ui->removal == c && !ui->timer, "permanent removal targets the selected screen identity");
    Check(!controller->Dispatch(AppCommand::DeleteToTrash) && !controller->Dispatch(AppCommand::Next) &&
              ui->permanent && ui->removal == c,
          "pending confirmation blocks repeated removal and navigation");
    ui->removed(Result<void>::Failure({ErrorDomain::FileSystem, ErrorCode::Cancelled, 0, "cancel"}));
    Check(ui->timer && view->multi && !view->removing, "cancelled deletion resumes playback");
    controller->Dispatch(AppCommand::DeleteToTrash, 1);
    ui->removed(Result<void>::Failure({ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "unavailable"}));
    Check(ui->timer && !ui->permanent && view->multi && !view->removing && view->sequential.total == 3 &&
              view->screens[0].current_path == a && view->screens[1].current_path == c && view->screens[1].removable,
          "failed Trash preserves both selections and resumes without permanent fallback");
    controller->Dispatch(AppCommand::DeleteToTrash, 1);
    ui->removed(Result<void>::Success());
    Check(!ui->permanent && !view->multi && view->screens.size() == 1 && view->screens[0].current_path == b,
          "removing the last entry selects its predecessor and stops multi-monitor mode");

    controller->Dispatch(AppCommand::ToggleMultiMonitorRandomSlideshow, 0, 2);
    const auto first = view->screens[0].current_path;
    const auto second = view->screens[1].current_path;
    Check(controller->SlideProgress().position == view->random.position, "F6 reports shuffle cycle progress");
    std::exchange(ui->timer, {})();
    Check(first != second && view->screens[0].current_path == second && view->screens[1].current_path == first,
          "two images rotate together across two screens");
    controller->ProfileChanged();
    Check(!ui->timer && view->screens[0].state == ScreenState::Loading &&
              view->screens[1].state == ScreenState::Loading,
          "profile change invalidates every display");
    workers.Drain();
    // Change the profile again while the first refresh is waiting for UI delivery.
    const auto previous_generation = view->screens[0].generation;
    controller->ProfileChanged();
    ui->Flush();
    Check(!ui->timer && view->screens[0].generation != previous_generation &&
              view->screens[0].state == ScreenState::Loading && view->screens[1].state == ScreenState::Loading,
          "stale color conversions cannot resume playback or restore an old frame");
    workers.Drain();
    ui->Flush();
    Check(ui->timer && view->screens[0].state == ScreenState::Ready && view->screens[1].state == ScreenState::Ready &&
              view->screens[0].current_path == second && view->screens[1].current_path == first,
          "the latest profile refresh keeps both selections and resumes playback");
    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 1, 2);
    Check(view->multi && !view->slideshow.random() && view->screens[0].current_path == second,
          "switching F6 to F5 on a secondary keeps the primary selection");
    controller->Dispatch(AppCommand::AdvanceScreen, 1);
    Check(view->screens[0].current_path == first && view->screens[1].current_path == second,
          "scrolling a full set rotates the images together");
    auto pending = ui->timer;
    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 1, 2);
    pending();
    Check(!view->multi && !ui->timer && view->screens.size() == 1 && view->screens[0].current_path == first,
          "stopping from a secondary keeps the current primary and discards stale ticks");
    controller->Open(a);
    ui->Complete({a, b, c});
    controller->Dispatch(AppCommand::ToggleMultiMonitorSlideshow, 0, 3);
    workers.Drain();
    controller->CloseSecondary(1);
    workers.Drain();
    ui->Flush();
    Check(view->multi && view->screens.size() == 2 && view->screens[1].current_path == c &&
              view->screens[1].state == ScreenState::Ready && ui->timer,
          "closing a loading secondary preserves the other displays and rejects stale deliveries");
    tick();
    Check(view->screens[0].current_path == b, "the closed display's image rejoins the sequence");
    controller->CloseSecondary(1);
    Check(!view->multi && !ui->timer && view->screens[0].current_path == b,
          "closing the last secondary restores single-screen browsing");
    controller->Open(a);
    ui->Complete({a, b, c});
    workers.Drain();
    ui->Flush();
    controller->Dispatch(AppCommand::DeleteToTrash);
    ui->removed(Result<void>::Success());
    Check(view->screens[0].current_path == b && view->sequential.total == 2 && !view->can_previous,
          "removing the first image selects its successor");
    controller->Open(a);
    ui->Complete({a}, true);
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

    {
        store->capacity = 256;
        std::vector<PlatformPath> batch;
        for (int i = 0; i < 32; ++i)
        {
            batch.push_back(Path("/many/img-" + std::to_string(100 + i) + ".jpg"));
        }
        controller->Open(batch.front());
        ui->Batch(batch);
        Check(cache.Snapshot().queued == 24, "streaming scan bounds speculative preload to nearby neighbors");
        ui->Complete({});
        Check(cache.Snapshot().queued == 31, "scan completion queues the full folder for background decoding");
        workers.Drain();
        ui->Flush();
        Check(cache.CachedCount() == 32 && cache.Snapshot().queued == 0,
              "background decoding finishes the entire folder without manual navigation");
        // If an initial unsorted batch starts a priority decode that is superseded by an earlier-sorting file,
        // the superseded in-flight decode still lands in cache when the preload queue requests it.
        const auto first_found = Path("/unsorted/z.jpg");
        const auto earlier = Path("/unsorted/a.jpg");
        controller->Open(Path("/unsorted"));
        ui->Batch({first_found});
        ui->Complete({earlier});
        workers.Drain();
        ui->Flush();
        Check(cache.CachedCount() == 2 && cache.Snapshot().queued == 0,
              "superseded priority decode requested by preload still populates the cache");
        store->capacity = 64;
    }

    controller->Open(b);
    ui->Complete({b, c}, true);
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
    Check(CalculateFitWithoutUpscaling({22, 22}, {15, 15}, &result) && result.width == 15 && result.height == 15,
          "exact fit has no extra one-pixel border");
    Check(CalculateFitWithoutUpscaling({11, 22}, {31, 15}, &result) && result.width == 7 && result.height == 15,
          "portrait fit preserves height and floors the other edge");
    Check(CalculateFitWithoutUpscaling({100000, 1}, {70000, 60000}, &result) && result.width == 70000 &&
              result.height == 1, "panorama fit avoids overflow and retains at least one row");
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

void TestImageSignatures()
{
    const unsigned char png[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    for (std::size_t size = 0; size < sizeof(png); ++size)
    {
        Check(DetectImageFormat(png, size) == DetectedImageFormat::Unknown, "short PNG signature stays unknown");
    }
    Check(DetectImageFormat(png, sizeof(png)) == DetectedImageFormat::PNG, "complete PNG signature");
    unsigned char box[] = {0, 0, 0, 16, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm',
                           'h', 'e', 'i', 'c', 'm', 'i', 'f', '1'};
    Check(DetectImageFormat(box, sizeof(box)) == DetectedImageFormat::Unknown,
          "ignore minor version and brands beyond the declared box");
    box[3] = 20;
    Check(DetectImageFormat(box, sizeof(box)) == DetectedImageFormat::HEIF, "recognize compatible HEIF brand");
    const unsigned char extended[] = {0, 0, 0, 1, 'f', 't', 'y', 'p', 0, 0, 0, 0, 0, 0, 0, 24,
                                      'h', 'e', 'i', 'c', 0, 0, 0, 0};
    Check(DetectImageFormat(extended, sizeof(extended)) == DetectedImageFormat::HEIF &&
              DetectImageFormat(extended, 16) == DetectedImageFormat::Unknown,
          "extended HEIF box has a bounded major brand");
    Check(DetectImageFormat(nullptr, 32) == DetectedImageFormat::Unknown, "null input cannot be probed");
}

void TestRasterHeaders()
{
    unsigned char gif[13] = {'G', 'I', 'F', '8', '7', 'a', 1, 0, 1, 0};
    Check(DetectRasterFormat(gif, sizeof(gif)) == RasterFormat::Gif &&
              ValidRasterHeader(RasterFormat::Gif, gif, sizeof(gif)), "GIF87a logical screen is recognized");
    gif[7] = gif[9] = 255;
    Check(!ValidRasterHeader(RasterFormat::Gif, gif, sizeof(gif)), "oversized GIF screen is rejected");

    unsigned char bmp[26] = {'B', 'M'};
    bmp[14] = 40;
    bmp[18] = 1;
    bmp[22] = bmp[23] = bmp[24] = bmp[25] = 255;
    Check(ValidRasterHeader(RasterFormat::Bmp, bmp, sizeof(bmp)), "negative BMP height means top down");
    bmp[22] = bmp[23] = bmp[24] = 0;
    bmp[25] = 128;
    Check(!ValidRasterHeader(RasterFormat::Bmp, bmp, sizeof(bmp)), "minimum signed BMP height is rejected");
    Check(!ValidRasterHeader(RasterFormat::Bmp, bmp, 18), "short BMP dimension fields are rejected");
}

void TestFileList()
{
    for (const auto& entry : kImageExtensions)
    {
        const auto name = std::string("photo") + std::string(entry.suffix);
        const std::wstring wide(name.begin(), name.end());
        Check(ImageFamilyForName(std::string_view(name)) == entry.family &&
                  ImageFamilyForName(std::wstring_view(wide)) == entry.family,
              "both native path types use the same extension table");
    }
    Check(ImageFamilyForName(std::wstring_view(L"a.JpE")) == ImageFamily::JPEG &&
              ImageFamilyForName(std::string_view("b.HIF")) == ImageFamily::HEIF &&
              ImageFamilyForName(std::string_view("a.png.bak")) == ImageFamily::Unsupported,
          "suffix matching is case insensitive and anchored");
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
    for (int i = 0; i < 1000; ++i)
    {
        files.Add(Path("photo-" + std::to_string(1000 + i)));
    }
    files.MoveTo(Path("photo-1500"));
    const auto nearby = files.PreloadPaths(4);
    Check(nearby == std::vector<PlatformPath>{Path("photo-1501"), Path("photo-1499"), Path("photo-1502"),
                                             Path("photo-1503")},
          "bounded preload walks in both directions with a forward bias");
    const auto all = files.PreloadFromCurrent();
    Check(all.size() == files.Size() && all.front() == files.CurrentPath() &&
              std::equal(nearby.begin(), nearby.end(), all.begin() + 1) &&
              std::set<PlatformPath>(all.begin(), all.end()).size() == files.Size(),
          "full target-size preload starts with the same neighbors and covers the list once");
    constexpr auto reserve = CachePolicy::kFreeSpaceReserve;
    Check(!CachePolicy::Fits(reserve - 1, 1) && !CachePolicy::Fits(reserve, 1) &&
              !CachePolicy::Fits(reserve + 3, 4) && CachePolicy::Fits(reserve + 4, 4),
          "cache capacity preserves the reserve without unsigned underflow");
}

void TestExifOrientation()
{
    const unsigned char exif[] = {'E', 'x', 'i',  'f',  0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0,
                                  1,   0,   0x12, 0x01, 3, 0, 1,   0,   0,  0, 6, 0, 0, 0};
    Check(exif::GetOrientation(exif, sizeof(exif)) == 6, "EXIF parser reads orientation");
}

void TestSlideShow()
{
    Check(OverlayStatistics::Percent(1, 0) == 0 && OverlayStatistics::Percent(2, 3) == 66 &&
              OverlayStatistics::Percent(3000000000U, 4000000000U) == 75,
          "diagnostic percentages handle empty and large folders");
    Check(OverlayStatistics::TargetTotal(8, 2, 1, 1, 1) == 8 && OverlayStatistics::TargetTotal(3, 2, 1, 1, 1) == 5,
          "readiness includes pending discoveries and failed entries");
    Check(OverlayStatistics::Seconds(125, false) == "0.125" && OverlayStatistics::Seconds(1625, true) == "1,625" &&
              OverlayStatistics::Seconds(10000, false) == "10.00", "diagnostics preserve exact playback intervals");
    Check(OverlayStatistics::AverageMilliseconds(0, 0, false) == "0.0" &&
              OverlayStatistics::AverageMilliseconds(1500, 2, true) == "0,8", "localized weighted decode average");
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
    Check(!show.CanIncreaseSpeed() && show.CanDecreaseSpeed(), "only slower is available at the minimum");
    Check(show.OnTimer() == SlideShowNavigation::None, "slideshow waits for decoding");
    Check(show.OnImageReady() && show.OnTimer() == SlideShowNavigation::Sequential, "ready slide advances in order");

    ImgFileList files(42);
    files.Add(Path("a"));
    files.Add(Path("b"));
    files.Add(Path("c"));
    files.MoveToLast();
    Check(!files.AdvanceSlide(SlideShowNavigation::None), "inactive timer leaves the list unchanged");
    Check(files.AdvanceSlide(show.OnTimer()) && files.CurrentPath() == Path("a"), "sequential playback wraps");
    show.Start(SlideShowMode::Random);
    Check(show.interval() == 125, "switching modes preserves speed");
    show.SetInterval(9875);
    Check(show.DecreaseSpeed() && !show.DecreaseSpeed() && show.interval() == 10000, "maximum slideshow interval");
    Check(show.CanIncreaseSpeed() && !show.CanDecreaseSpeed(), "only faster is available at the maximum");
    Check(show.OnTimer() == SlideShowNavigation::Random, "switch to shuffled playback");
    files.BeginSlideShow(SlideShowMode::Random);
    std::set<PlatformPath> seen{files.CurrentPath()};
    for (std::size_t i = 1; i < files.Size(); ++i)
    {
        Check(files.AdvanceSlide(show.OnTimer()) && seen.insert(files.CurrentPath()).second, "each slide appears once per cycle");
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
    Check(slides.Select(files, 1, false) && slides.Path(1) == Path("b"), "second monitor starts with next image");
    Check(files.CurrentPath() == Path("a"), "secondary display preserves primary selection");
    slides.Select(files, 0, false);
    Check(slides.Path(0) == Path("b") && slides.Path(1) == Path("a"), "two images swap on two monitors");

    for (bool random : {false, true})
    {
        files.MoveToFirst();
        files.BeginSlideShow(random ? SlideShowMode::Random : SlideShowMode::Sequential);
        slides.Start(files, 3);
        Check(slides.Select(files, 1, random) && slides.Select(files, 2, random) &&
                  slides.Path(1) == Path("b") && slides.Path(2) == Path("a"),
              "surplus screens reuse images only after all files are shown");
        Check(slides.Select(files, 2, random) && slides.Path(2) == Path("b") && files.CurrentPath() == slides.Path(0),
              "rotation changes the requested display even with adjacent duplicates");
    }

    files.Add(Path("c"));
    files.MoveToFirst();
    slides.Start(files, 2);
    slides.Select(files, 1, false);
    Check(slides.NextTarget() == 0 && slides.Select(files, 0, false) && files.CurrentPath() == Path("c"),
          "primary advances past the secondary image");
    Check(slides.NextTarget() == 1 && slides.Select(files, 1, false) && slides.Path(1) == Path("a"),
          "secondary wraps to the first image");
    Check(slides.NextTarget() == 0 && files.CurrentPath() == Path("c"), "round robin returns to primary");

    files.Add(Path("d"));
    slides.Sync({Path("c"), Path("a")}, Path("d"));
    Check(slides.Select(files, 1, false) && slides.Path(1) == Path("b") && files.CurrentPath() == Path("c"),
          "targeted sequential advance skips the visible file after wrapping");
    Check(slides.Select(files, 1, false) && slides.Path(1) == Path("d") && files.CurrentPath() == Path("c"),
          "repeated secondary advances skip the primary");
    files.BeginRandomCycle();
    slides.Start(files, 3);
    for (std::size_t i = 1; i <= 30; ++i)
    {
        const auto index = i % 3;
        const auto previous = slides.Path(index);
        Check(slides.Select(files, index, true), "random selection succeeds across shuffle cycles");
        Check(slides.Path(index) != previous, "target receives a new slide");
        Check(std::set<PlatformPath>{slides.Path(0), slides.Path(1), slides.Path(2)}.size() == 3,
              "random playback excludes visible images");
    }
}

void TestCursorIdlePolicy()
{
    CursorIdlePolicy cursor;
    const auto initial = cursor.OnActivity(0);
    Check(initial.visibility == CursorVisibilityAction::Show && initial.arm_idle_timer,
          "entering an image starts cursor tracking");
    Check(!cursor.OnActivity(750000).arm_idle_timer, "movement reuses the pending timer");
    const auto early = cursor.OnIdleTimer(1000000, 1000000);
    Check(early.arm_idle_timer && early.idle_timer_delay == 750 && early.visibility == CursorVisibilityAction::None,
          "timer waits a full second after the latest movement");
    const auto idle = cursor.OnIdleTimer(1750000, 1000000);
    Check(idle.visibility == CursorVisibilityAction::Hide && idle.cancel_idle_timer,
          "idle image hides the cursor exactly once");
    Check(cursor.OnIdleTimer(2000000, 1000000).visibility == CursorVisibilityAction::None,
          "stale timer cannot hide the cursor again");
    Check(cursor.OnActivity(2100000).visibility == CursorVisibilityAction::Show, "movement reveals the cursor");
    cursor.SetAutoHideEnabled(false);
    Check(!cursor.OnActivity(2200000).arm_idle_timer &&
              cursor.OnIdleTimer(3300000, 1000000).visibility == CursorVisibilityAction::None,
          "menus and non-image content suppress idle hiding");
    cursor.SetAutoHideEnabled(true);
    Check(cursor.OnActivity(3400000).arm_idle_timer, "returning to the image restarts tracking");
    cursor.OnIdleTimer(4400000, 1000000);
    Check(cursor.SetAutoHideEnabled(false) == CursorVisibilityAction::Show, "focus loss reveals a hidden cursor");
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
    TestImageSignatures();
    TestRasterHeaders();
    TestFileList();
    TestFrameCache();
    TestController();
    TestExifOrientation();
    TestSlideShow();
    TestMultiMonitorSlides();
    TestCursorIdlePolicy();
    TestResampler();

    if (failures != 0)
    {
        std::cerr << failures << " portable core assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All portable core tests passed.\n";
    return 0;
}
