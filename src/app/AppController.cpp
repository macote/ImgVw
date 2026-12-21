#include "AppController.h"

#include <algorithm>

AppController::AppController(Services services, unsigned interval) : services_(std::move(services))
{
    view_.slideshow = SlideShowStateMachine(interval);
}

void AppController::Publish()
{
    if (closed_)
    {
        return;
    }
    ++view_.generation;
    view_.sequential = files_ ? files_->GetSequentialProgress() : ImgFileListProgress{};
    view_.random = files_ ? files_->GetRandomProgress() : ImgFileListProgress{};
    view_.can_previous = view_.sequential.position > 1;
    view_.can_next = view_.sequential.position < view_.sequential.total;
    services_.present(std::make_shared<const AppViewState>(view_));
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
    view_.opened_path = std::move(path);
    view_.screens.front() = {};
    view_.close_requested = false;
    Scan(false);
}

void AppController::Scan(bool recursive)
{
    CancelScan();
    view_.recursive = recursive;
    view_.scan_error.clear();
    if (!files_)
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
    services_.files.Scan(view_.opened_path, recursive, [weak = weak_from_this(), id = scan_id_](auto result) {
        auto self = weak.lock();
        if (!self || self->closed_ || self->scan_id_ != id)
        {
            return;
        }
        auto& state = self->view_;
        state.scanning = false;
        if (!result || !result.Value() || result.Value()->Empty())
        {
            state.recursive = false;
            state.scan_error = result ? "No supported images." : result.Error().message;
            if (!self->files_)
            {
                auto& screen = state.screens.front();
                screen.state = ScreenState::Error;
                screen.error = state.scan_error;
            }
            self->Publish();
            return;
        }

        // Navigation can continue during a recursive scan. Use the selection at completion.
        auto& files = self->files_;
        const bool retained = files && result.Value()->MoveTo(files->CurrentPath());
        files = std::move(result).Value();
        if (state.slideshow.running() && state.slideshow.random())
        {
            files->BeginRandomCycle();
        }
        if (!retained)
        {
            self->Load(0, files->CurrentPath());
        }
        self->Publish();
        self->Preload();
        self->Schedule();
    });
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
    for (const auto& path : files_->PreloadPaths())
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
        std::any_of(view_.screens.begin(), view_.screens.end(),
                    [](const ScreenView& screen) { return screen.state == ScreenState::Loading; }))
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

void AppController::Advance(std::size_t index, bool rotate)
{
    if (rotate || sequence_.Select(*files_, index, view_.slideshow.random()))
    {
        Load(index, sequence_.Path(index));
    }
    sequence_.Restore(*files_);
}

void AppController::Tick()
{
    if (view_.multi)
    {
        if (files_->Size() <= requests_.size())
        {
            sequence_.Rotate(*files_);
            for (std::size_t i = 0; i < requests_.size(); ++i)
            {
                Advance(i, true);
            }
        }
        else
        {
            Advance(sequence_.NextTarget());
        }
    }
    else if (view_.slideshow.OnTimer() == SlideShowNavigation::Random ? files_->MoveToRandom()
                                                                     : files_->MoveToNext() || files_->MoveToFirst())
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

void AppController::Toggle(bool random, bool multi, std::size_t monitors)
{
    auto& show = view_.slideshow;
    const bool stop = show.running() && show.random() == random && view_.multi == multi;
    Stop();
    if (stop)
    {
        return;
    }
    if (random)
    {
        files_->BeginRandomCycle();
    }
    show.Start(random ? SlideShowMode::Random : SlideShowMode::Sequential);
    if (multi)
    {
        view_.multi = true;
        const auto count = std::max<std::size_t>(1, monitors);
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
    if (files_->MoveTo(path))
    {
        files_->RemoveCurrent();
        if (!files_->Empty() && files_->CurrentPath().Empty())
        {
            files_->MoveToPrevious();
        }
    }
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
        if (!view_.recursive && !view_.opened_path.Empty())
        {
            Scan(true);
        }
        return true;
    }
    if (command == AppCommand::IncreaseSlideshowSpeed || command == AppCommand::DecreaseSlideshowSpeed)
    {
        if (command == AppCommand::IncreaseSlideshowSpeed)
        {
            view_.slideshow.IncreaseSpeed();
        }
        else
        {
            view_.slideshow.DecreaseSpeed();
        }
        Publish();
        Schedule();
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
    case AppCommand::ShowCurrentPath:
        view_.show_path = !view_.show_path;
        Publish();
        return true;
    case AppCommand::DeleteToTrash:
    case AppCommand::DeletePermanently:
        Remove(screen, command == AppCommand::DeletePermanently);
        return true;
    case AppCommand::ToggleSlideshow:
    case AppCommand::ToggleRandomSlideshow:
    case AppCommand::ToggleMultiMonitorSlideshow:
    case AppCommand::ToggleMultiMonitorRandomSlideshow:
        Toggle(command == AppCommand::ToggleRandomSlideshow || command == AppCommand::ToggleMultiMonitorRandomSlideshow,
               command == AppCommand::ToggleMultiMonitorSlideshow ||
                   command == AppCommand::ToggleMultiMonitorRandomSlideshow,
               monitors);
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
    if (moved)
    {
        view_.scan_error.clear();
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
