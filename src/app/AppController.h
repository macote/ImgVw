#pragma once

#include "AppCommand.h"
#include "AppServices.h"
#include "SlideSequence.h"

// One UI-thread controller per browsing session. Services outlive Shutdown.
class AppController final : public std::enable_shared_from_this<AppController>
{
  public:
    struct Services
    {
        IFileSystem& files;
        IFileOperations& operations;
        ITimer& timer;
        std::shared_ptr<IUiDispatcher> dispatcher;
        std::function<FrameCache&()> cache;
        std::function<ImageSize(std::size_t)> target;
        std::function<void(std::shared_ptr<const AppViewState>)> present;
    };

    AppController(Services services, unsigned interval);
    void Open(PlatformPath path);
    bool Dispatch(AppCommand command, std::size_t screen = 0, std::size_t monitors = 1);
    void Pause(bool paused);
    static Result<void> ChangeProfile(IColorProfileStore& store, AppCommand command, const std::string& uri);
    void ProfileChanged();
    void Shutdown();

  private:
    struct Request
    {
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::any identity;
    };

    void Publish();
    void Scan(bool recursive);
    void CancelScan();
    void CancelRequests(std::size_t first);
    void Load(std::size_t index, const PlatformPath& path);
    void Preload();
    void Schedule();
    void Tick();
    void Stop();
    void Toggle(bool random, bool multi, std::size_t monitors);
    void Advance(std::size_t index, bool rotate = false);
    void Remove(std::size_t index, bool permanent);
    void Removed(const PlatformPath& path);

    Services services_;
    AppViewState view_;
    std::shared_ptr<ImgFileList> files_;
    std::vector<Request> requests_{1};
    SlideSequence sequence_;
    std::uint64_t scan_id_{};
    std::uint64_t frame_id_{};
    std::uint64_t timer_id_{};
    bool paused_{};
    bool closed_{};
    bool reload_pending_{};
};
