#include "AppController.h"

#include <algorithm>

AppController::AppController(Services services, unsigned interval) : services_(std::move(services))
{
    view_.slideshow = SlideShowStateMachine(interval);
}

std::shared_ptr<const AppViewState> AppController::Snapshot() const
{
    return std::make_shared<const AppViewState>(view_);
}

// Computing a sorted position walks the list. Only request secondary positions while diagnostics are visible.
ImgFileListProgress AppController::FolderProgress(std::size_t screen) const
{
    if (!files_ || screen >= view_.screens.size())
    {
        return {};
    }
    return screen == 0 ? view_.sequential : files_->GetSequentialProgress(view_.screens[screen].current_path);
}

ImgFileListProgress AppController::SlideProgress() const
{
    if (view_.slideshow.random())
    {
        return view_.random;
    }
    return view_.multi && files_ ? files_->GetSequentialProgress(sequence_.Cursor()) : view_.sequential;
}

void AppController::Publish()
{
    if (closed_)
    {
        return;
    }
    if (view_.slideshow.running())
    {
        const bool loading = std::any_of(view_.screens.begin(), view_.screens.end(),
                                         [](const ScreenView& screen) { return screen.state == ScreenState::Loading; });
        view_.slideshow.OnDisplaySelection(true, !loading);
    }
    ++view_.generation;
    view_.sequential = files_ ? files_->GetSequentialProgress() : ImgFileListProgress{};
    view_.random = files_ ? files_->GetRandomProgress() : ImgFileListProgress{};
    view_.can_previous = view_.sequential.position > 1;
    view_.can_next = view_.sequential.position < view_.sequential.total;
    services_.present(Snapshot());
}

void AppController::CancelScan()
{
    ++scan_id_;
    view_.scanning = false;
    services_.files.CancelScan();
}

void AppController::CancelRequests(std::size_t first)
{
    for (std::size_t i = first; i < requests_.size(); ++i)
    {
        if (requests_[i].cancelled)
        {
            requests_[i].cancelled->store(true);
        }
    }
}

void AppController::Shutdown()
{
    if (!closed_)
    {
        closed_ = true;
        CancelScan();
        CancelRequests(0);
        services_.timer.Cancel();
    }
}

void AppController::Open(PlatformPath path)
{
    if (closed_ || view_.removing)
    {
        return;
    }
    Stop();
    CancelRequests(0);
    if (files_)
    {
        services_.cache().Clear();
    }
    files_.reset();
    reload_pending_ = false;
    subfolders_.clear();
    search_pending_ = false;
    view_.opened_path = std::move(path);
    view_.screens.front() = {};
    view_.close_requested = false;
    Scan(false);
}

void AppController::Scan(bool recursive)
{
    CancelScan();
    view_.recursive = recursive;
    view_.can_search_subfolders = !recursive && !search_pending_;
    view_.scan_error.clear();
    if (files_)
    {
        // Pin the current image even when the user has not navigated since opening the folder.
        files_->MoveTo(files_->CurrentPath());
    }
    else
    {
        auto& screen = view_.screens.front();
        screen = {};
        screen.generation = ++frame_id_;
        screen.state = ScreenState::Scanning;
        screen.current_path = view_.opened_path;
        screen.display_path = screen.current_path.DisplayUtf8();
    }
    view_.scanning = true;
    Publish();
    IFileSystem::ScanRequest request{view_.opened_path, recursive, subfolders_};
    services_.files.Scan(std::move(request), [weak = weak_from_this(), id = scan_id_](auto result) {
        if (auto self = weak.lock(); self && !self->closed_ && self->scan_id_ == id)
        {
            self->ReceiveScan(std::move(result));
        }
    });
}

void AppController::ReceiveScan(IFileSystem::ScanResult result)
{
    const auto old_size = files_ ? files_->Size() : 0;
    if (result && !result->paths.empty())
    {
        if (!files_)
        {
            files_ = std::make_unique<ImgFileList>();
        }
        for (const auto& path : result->paths)
        {
            files_->Add(path);
        }
        if (old_size == 0 && result->paths.front() == view_.opened_path)
        {
            files_->MoveTo(view_.opened_path);
        }
        const auto current = files_->CurrentPath();
        if (old_size == 0 || view_.screens.front().current_path != current)
        {
            Load(0, current);
        }
    }

    view_.scanning = result && !result->complete;
    if (!view_.scanning)
    {
        if (!view_.recursive && result)
        {
            subfolders_ = std::move(result.Value().subfolders);
        }
        view_.can_search_subfolders = !view_.recursive && !subfolders_.empty();
        if (std::exchange(search_pending_, false) && view_.can_search_subfolders)
        {
            Scan(true);
            return;
        }
        if (!result || result->incomplete_tree)
        {
            view_.scan_error = result ? "Some folders could not be read." : result.Error().message;
        }
        if (!files_)
        {
            auto& screen = view_.screens.front();
            screen.state = view_.scan_error.empty() ? ScreenState::NoImages : ScreenState::Error;
            screen.error = view_.scan_error;
        }
    }
    Publish();
    if (files_ && (!view_.scanning || files_->Size() != old_size))
    {
        Preload();
    }
    // New batches must not keep postponing a running slideshow.
    if (old_size < 2 && files_ && files_->Size() >= 2)
    {
        Schedule();
    }
}

void AppController::Load(std::size_t index, const PlatformPath& path)
{
    auto& request = requests_[index];
    if (request.cancelled)
    {
        request.cancelled->store(true);
    }
    request = {std::make_shared<std::atomic<bool>>(false), {}};
    auto& screen = view_.screens[index];
    screen.current_path = path;
    screen.display_path = path.DisplayUtf8();
    screen.generation = ++frame_id_;
    screen.target = services_.target(index);
    screen.state = ScreenState::Loading;
    screen.frame.reset();
    screen.removable = false;
    screen.error.clear();
    auto& cache = services_.cache();
    if (auto hit = cache.Lookup(path, screen.target))
    {
        request.identity = std::move(hit->identity);
        screen.frame = std::move(*hit);
        screen.state = ScreenState::Ready;
        screen.removable = request.identity.has_value();
        return;
    }
    auto deliver = [weak = weak_from_this(), ui = services_.dispatcher, token = request.cancelled,
                    index](FrameCache::LoadResult result) {
        if (token->load())
        {
            return;
        }
        ui->Post([weak, token, index, result = std::move(result)]() mutable {
            auto self = weak.lock();
            if (!self || self->closed_ || token->load())
            {
                return;
            }
            auto& target = self->view_.screens[index];
            if (result.frame)
            {
                auto& identity = self->requests_[index].identity;
                identity = std::move(result.frame->identity);
                target.removable = identity.has_value();
                target.frame = std::move(*result.frame);
                target.state = ScreenState::Ready;
            }
            else
            {
                target.state = ScreenState::Error;
                target.error = std::move(result.error);
            }
            self->Publish();
            self->Schedule();
        });
    };
    cache.Request(path, screen.target, request.cancelled, std::move(deliver));
}

void AppController::Preload()
{
    std::vector<ImageSize> targets;
    for (const auto& screen : view_.screens)
    {
        const auto size = screen.target;
        if (size.width > 0 && size.height > 0 &&
            std::none_of(targets.begin(), targets.end(), [size](ImageSize other) {
                return size.width == other.width && size.height == other.height;
            }))
        {
            targets.push_back(size);
        }
    }
    std::vector<FrameKey> keys;
    // Keep streaming scan batches bounded; once discovery finishes, preload the full folder outward from selection.
    constexpr std::size_t kScanNeighborLimit = 24;
    // The primary selection also needs a cached frame at each other display resolution.
    const auto paths = view_.scanning ? files_->PreloadPaths(kScanNeighborLimit)
                                      : (targets.size() > 1 ? files_->PreloadFromCurrent() : files_->PreloadPaths());
    keys.reserve(paths.size() * targets.size());
    for (const auto& path : paths)
    {
        for (const auto size : targets)
        {
            keys.push_back({path, size});
        }
    }
    services_.cache().SetPreloadQueue(std::move(keys));
}

void AppController::Pause(bool paused)
{
    paused_ = paused;
    Schedule();
}

void AppController::Schedule()
{
    if (closed_)
    {
        return;
    }
    ++timer_id_;
    services_.timer.Cancel();
    if (paused_ || view_.removing || !view_.slideshow.running() || !files_ || files_->Size() < 2 ||
        view_.slideshow.waiting_for_image())
    {
        return;
    }
    services_.timer.Arm(view_.slideshow.interval(), [weak = weak_from_this(), id = timer_id_] {
        if (auto self = weak.lock(); self && !self->closed_ && id == self->timer_id_)
        {
            self->Tick();
        }
    });
}

void AppController::Advance(std::size_t index)
{
    if (!sequence_.Select(*files_, index, view_.slideshow.random()))
    {
        return;
    }
    for (std::size_t i = 0; i < requests_.size(); ++i)
    {
        if (view_.screens[i].current_path != sequence_.Path(i))
        {
            Load(i, sequence_.Path(i));
        }
    }
}

void AppController::Tick()
{
    if (view_.multi)
    {
        Advance(sequence_.NextTarget());
    }
    else if (files_->AdvanceSlide(view_.slideshow.OnTimer()))
    {
        Load(0, files_->CurrentPath());
    }
    Publish();
    Preload();
    Schedule();
}

void AppController::Stop()
{
    ++timer_id_;
    services_.timer.Cancel();
    view_.slideshow.Stop();
    view_.multi = false;
    CancelRequests(1);
    requests_.resize(1);
    view_.screens.resize(1);
    sequence_ = {};
}

void AppController::CloseSecondary(std::size_t index)
{
    if (closed_ || !view_.multi || index == 0 || index >= requests_.size())
    {
        return;
    }
    if (requests_.size() == 2)
    {
        Stop();
        Publish();
        return;
    }

    // Pending completions capture the old screen index. Reissue only the loads that moved.
    CancelRequests(index);
    sequence_.RemoveScreen(index);
    requests_.erase(requests_.begin() + index);
    view_.screens.erase(view_.screens.begin() + index);
    for (std::size_t i = index; i < requests_.size(); ++i)
    {
        if (view_.screens[i].state == ScreenState::Loading)
        {
            Load(i, view_.screens[i].current_path);
        }
    }
    Publish();
    Preload();
    Schedule();
}

void AppController::Toggle(bool random, bool multi, std::size_t monitors)
{
    auto& show = view_.slideshow;
    const auto count = view_.multi ? requests_.size() : monitors;
    const bool stop = show.running() && show.random() == random && view_.multi == multi;
    Stop();
    if (stop)
    {
        return;
    }
    const auto mode = random ? SlideShowMode::Random : SlideShowMode::Sequential;
    files_->BeginSlideShow(mode);
    show.Start(mode);
    if (multi)
    {
        view_.multi = true;
        requests_.resize(count);
        view_.screens.resize(count);
        sequence_.Start(*files_, count);
        // Materialize native displays before querying their target sizes.
        Publish();
        for (std::size_t i = 1; i < count; ++i)
        {
            Advance(i);
        }
        Preload();
    }
}

void AppController::Remove(std::size_t index, bool permanent)
{
    const auto& screen = view_.screens[index];
    if (!screen.removable)
    {
        return;
    }
    view_.removing = true;
    Schedule();
    Publish();
    services_.operations.Remove(index, requests_[index].identity, permanent,
                                [weak = weak_from_this(), path = screen.current_path](Result<void> result) {
        auto self = weak.lock();
        if (!self || self->closed_)
        {
            return;
        }
        self->view_.removing = false;
        if (result)
        {
            self->Removed(path);
        }
        else
        {
            self->Publish();
            self->Schedule();
        }
        if (self->reload_pending_ && !self->closed_)
        {
            self->ProfileChanged();
        }
        else
        {
            self->RefreshTargets();
        }
    });
}

void AppController::Removed(const PlatformPath& path)
{
    Stop();
    const bool rescan = view_.scanning;
    CancelScan();
    if (view_.opened_path == path)
    {
        view_.opened_path = path.Parent();
    }
    services_.cache().Remove(path);
    files_->RemoveAndSelectNeighbor(path);
    if (files_->Empty())
    {
        CancelRequests(0);
        files_.reset();
        view_.screens.front() = {};
        view_.close_requested = !rescan;
    }
    else
    {
        Load(0, files_->CurrentPath());
        Preload();
    }
    if (rescan)
    {
        Scan(view_.recursive);
    }
    else
    {
        Publish();
    }
}

Result<void> AppController::ChangeProfile(IColorProfileStore& store, AppCommand command, const std::string& uri)
{
    if (command == AppCommand::UseBundledCmykProfile)
    {
        return store.Reset();
    }
    if (command == AppCommand::SelectDefaultCmykProfile && !uri.empty())
    {
        return store.Save(uri);
    }
    return Result<void>::Failure({ErrorDomain::ColorManagement, ErrorCode::InvalidArgument, 0, "Select a profile."});
}

void AppController::ProfileChanged()
{
    if (closed_ || !files_)
    {
        return;
    }
    reload_pending_ = view_.removing;
    if (!reload_pending_)
    {
        services_.cache().Clear();
        Dispatch(AppCommand::Reload);
    }
}

void AppController::RefreshTargets()
{
    if (closed_ || !view_.sequential.total || view_.removing)
    {
        return;
    }
    bool changed = false;
    for (std::size_t i = 0; i < view_.screens.size(); ++i)
    {
        const auto& screen = view_.screens[i];
        const auto size = services_.target(i);
        if (size.width > 0 && size.height > 0 &&
            (size.width != screen.target.width || size.height != screen.target.height))
        {
            Load(i, screen.current_path);
            changed = true;
        }
    }
    if (changed)
    {
        Preload();
        Publish();
        Schedule();
    }
}

bool AppController::Dispatch(AppCommand command, std::size_t screen, std::size_t monitors)
{
    if (closed_ || screen >= requests_.size())
    {
        return false;
    }
    if (command == AppCommand::Cancel)
    {
        Shutdown();
        return true;
    }
    if (command == AppCommand::DismissPathForDiagnostics)
    {
        if (view_.overlay.filename_visible(false))
        {
            view_.overlay.OnStatsRequested(true);
            Publish();
        }
        return true;
    }
    if (command == AppCommand::StopSlideshow)
    {
        Stop();
        Publish();
        return true;
    }
    if (view_.removing)
    {
        return false;
    }
    if (command == AppCommand::BrowseSubfolders)
    {
        if (view_.can_search_subfolders)
        {
            if (view_.scanning)
            {
                search_pending_ = true;
                view_.can_search_subfolders = false;
                Publish();
            }
            else
            {
                Scan(true);
            }
        }
        return true;
    }
    if (command == AppCommand::IncreaseSlideshowSpeed || command == AppCommand::DecreaseSlideshowSpeed)
    {
        const bool changed = command == AppCommand::IncreaseSlideshowSpeed ? view_.slideshow.IncreaseSpeed()
                                                                          : view_.slideshow.DecreaseSpeed();
        if (changed)
        {
            Publish();
            Schedule();
        }
        return true;
    }
    if (!files_)
    {
        return false;
    }
    bool moved = false;
    switch (command)
    {
    case AppCommand::Next:
        moved = files_->MoveToNext();
        break;
    case AppCommand::Previous:
        moved = files_->MoveToPrevious();
        break;
    case AppCommand::First:
        moved = files_->MoveToFirst();
        break;
    case AppCommand::Last:
        moved = files_->MoveToLast();
        break;
    case AppCommand::Random:
        moved = files_->MoveToRandom();
        break;
    case AppCommand::ToggleCurrentPath:
        view_.overlay.ToggleFilename(false);
        Publish();
        return true;
    case AppCommand::DeleteToTrash:
    case AppCommand::DeletePermanently:
        Remove(screen, command == AppCommand::DeletePermanently);
        return true;
    case AppCommand::ToggleSlideshow:
    case AppCommand::ToggleRandomSlideshow:
        Toggle(command == AppCommand::ToggleRandomSlideshow, false, 1);
        break;
    case AppCommand::ToggleMultiMonitorSlideshow:
    case AppCommand::ToggleMultiMonitorRandomSlideshow:
        if (monitors < 2)
        {
            return true;
        }
        Toggle(command == AppCommand::ToggleMultiMonitorRandomSlideshow, true, monitors);
        break;
    case AppCommand::AdvanceScreen:
        if (view_.multi && view_.screens[screen].state != ScreenState::Loading)
        {
            Advance(screen);
            Preload();
        }
        break;
    case AppCommand::Reload:
        for (std::size_t i = 0; i < requests_.size(); ++i)
        {
            Load(i, view_.screens[i].current_path);
        }
        Preload();
        break;
    default:
        return false;
    }
    if (!moved && (command == AppCommand::Next || command == AppCommand::Previous ||
                   command == AppCommand::First || command == AppCommand::Last))
    {
        return true;
    }
    if (moved)
    {
        if (view_.slideshow.running() && view_.slideshow.random() && command != AppCommand::Random)
        {
            files_->BeginRandomCycle();
        }
        Load(0, files_->CurrentPath());
        Preload();
    }
    Publish();
    Schedule();
    return true;
}
