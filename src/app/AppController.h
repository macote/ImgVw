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
    std::shared_ptr<const AppViewState> Snapshot() const;
    ImgFileListProgress FolderProgress(std::size_t screen) const;
    ImgFileListProgress SlideProgress() const;
    void Open(PlatformPath path);
    bool Dispatch(AppCommand command, std::size_t screen = 0, std::size_t monitors = 1);
    void Pause(bool paused);
    void CloseSecondary(std::size_t index);
    static Result<void> ChangeProfile(IColorProfileStore& store, AppCommand command, const std::string& uri);
    void ProfileChanged();
    void RefreshTargets();
    void Shutdown();

  private:
    struct Request
    {
        std::shared_ptr<std::atomic<bool>> cancelled;
        std::any identity;
    };

    void Publish();
    void Scan(bool recursive);
    void ReceiveScan(IFileSystem::ScanResult result);
    void CancelScan();
    void CancelRequests(std::size_t first);
    void Load(std::size_t index, const PlatformPath& path);
    void Preload();
    void Schedule();
    void Tick();
    void Stop();
    void Toggle(bool random, bool multi, std::size_t monitors);
    void Advance(std::size_t index);
    void Remove(std::size_t index, bool permanent);
    void Removed(const PlatformPath& path);

    Services services_;
    AppViewState view_;
    std::unique_ptr<ImgFileList> files_;
    std::vector<PlatformPath> subfolders_;
    bool search_pending_{};
    std::vector<Request> requests_{1};
    SlideSequence sequence_;
    std::uint64_t scan_id_{};
    std::uint64_t frame_id_{};
    std::uint64_t timer_id_{};
    bool paused_{};
    bool closed_{};
    bool reload_pending_{};
};
