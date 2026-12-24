#include "GtkViewerWindow.h"
#include "OverlayStatistics.h"

#include <cmath>
#include <cstdarg>
#include <deque>
#include <mutex>

namespace ImgvwGtk
{
gboolean RefreshDiagnostics(gpointer data);
class Dispatcher final : public IUiDispatcher
{
  public:
    void Post(std::function<void()> action) override
    {
        // Never re-enter a controller while it is updating a group of screens.
        using Callback = std::function<void()>;
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            (*static_cast<Callback*>(data))();
            return G_SOURCE_REMOVE;
        }, new Callback(std::move(action)), [](gpointer data) { delete static_cast<Callback*>(data); });
    }
};

void Browser::Arm(unsigned milliseconds, std::function<void()> action)
{
    using Callback = std::function<void()>;
    Cancel();
    timer = g_timeout_add_full(G_PRIORITY_DEFAULT, milliseconds, [](gpointer data) -> gboolean {
        (*static_cast<Callback*>(data))();
        return G_SOURCE_REMOVE;
    }, new Callback([this, action = std::move(action)] {
        timer = 0;
        action();
    }), [](gpointer data) { delete static_cast<Callback*>(data); });
}

Browser::~Browser()
{
    g_clear_handle_id(&target_idle, g_source_remove);
    g_clear_handle_id(&pending_open_timer, g_source_remove);
    g_clear_handle_id(&cursor_timer, g_source_remove);
    g_clear_handle_id(&refresh, g_source_remove);
    if (controller)
    {
        controller->Shutdown();
        CloseScreens();
    }
    if (cache)
    {
        // Joining decoder workers can take time. Keep the main loop alive until cleanup finishes.
        auto* app = g_application_get_default();
        g_application_hold(app);
        auto* cleanup = g_task_new(app, nullptr, [](GObject* source, GAsyncResult*, gpointer) {
            g_application_release(G_APPLICATION(source));
        }, nullptr);
        g_task_set_task_data(cleanup, new std::shared_ptr<PlatformFrameCache>(std::move(cache)), nullptr);
        g_task_run_in_thread(cleanup, [](GTask* task, gpointer, gpointer data, GCancellable*) {
            delete static_cast<std::shared_ptr<PlatformFrameCache>*>(data);
            g_task_return_boolean(task, true);
        });
        g_object_unref(cleanup);
    }
}

Browser& State(GtkWindow* window)
{
    return *static_cast<Browser*>(g_object_get_data(G_OBJECT(window), "browser"));
}

std::shared_ptr<PlatformFrameCache> Browser::Cache()
{
    if (owner)
    {
        return State(owner).Cache();
    }
    if (!cache)
    {
        cache = std::make_shared<PlatformFrameCache>();
    }
    return cache;
}

void Browser::CloseScreens()
{
    if (!monitors)
    {
        return;
    }
    if (refresh)
    {
        SetDiagnostics(screens.front(), false);
    }
    g_clear_handle_id(&target_idle, g_source_remove);
    for (auto* screen : screens)
    {
        auto& state = screen == window ? *this : State(screen);
        g_signal_handlers_disconnect_by_data(state.assigned_monitor, screen);
        g_clear_object(&state.assigned_monitor);
    }
    g_signal_handler_disconnect(monitors, monitor_handler);
    monitors = nullptr;
    if (!was_fullscreen)
    {
        gtk_window_unfullscreen(screens.front());
    }
    for (std::size_t i = 1; i < screens.size(); ++i)
    {
        gtk_window_destroy(screens[i]);
    }
    screens.clear();
}

std::string FormatItemOverlay(const ScreenView& screen)
{
    if (screen.display_path.empty())
    {
        return {};
    }
    if (screen.state == ScreenState::Loading)
    {
        return std::string("[") + Text(Messages::StatsRowLoading) + "] " + screen.display_path;
    }
    if (screen.state == ScreenState::Ready && screen.frame)
    {
        const auto& frame = *screen.frame;
        const int width = frame.source_width > 0 ? frame.source_width : frame.width;
        const int height = frame.source_height > 0 ? frame.source_height : frame.height;
        std::string details;
        if (width > 0 && height > 0)
        {
            details = std::to_string(width) + " \xC3\x97 " + std::to_string(height) + " px";
        }
        if (frame.has_file_size)
        {
            g_autofree char* size = g_format_size_full(frame.file_size, G_FORMAT_SIZE_IEC_UNITS);
            if (!details.empty())
            {
                details += " \xC2\xB7 ";
            }
            details += size;
        }
        if (!details.empty())
        {
            return screen.display_path + "\n" + details;
        }
    }
    return screen.display_path;
}

void UpdatePathOverlay(Browser& browser)
{
    const auto& view = *browser.view;
    auto* label = GTK_WIDGET(browser.path_label);
    if (!view.sequential.total || browser.index >= view.screens.size())
    {
        gtk_label_set_text(browser.path_label, "");
        gtk_widget_set_visible(label, false);
        return;
    }

    const auto& screen = view.screens[browser.index];
    // Keep the previous caption (even when hidden) as long as the old picture remains on screen.
    if (screen.state != ScreenState::Loading || !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
    {
        const auto text = FormatItemOverlay(screen);
        gtk_label_set_text(browser.path_label, text.c_str());
    }
    const auto& primary = browser.owner ? State(browser.owner) : browser;
    gtk_widget_set_visible(label, view.overlay.filename_visible(primary.refresh != 0) &&
                                      *gtk_label_get_text(browser.path_label));
}

// Apply the invisible cursor only to the image area, never to window decorations or other applications.
void ApplyCursor(Browser& browser, CursorVisibilityAction action)
{
    if (action != CursorVisibilityAction::None)
    {
        gtk_widget_set_cursor_from_name(GTK_WIDGET(browser.overlay),
                                        action == CursorVisibilityAction::Hide ? "none" : nullptr);
    }
}

gboolean CursorIdle(gpointer data)
{
    auto& browser = State(GTK_WINDOW(data));
    browser.cursor_timer = 0;
    const auto actions = browser.cursor.OnIdleTimer(g_get_monotonic_time(), G_USEC_PER_SEC);
    ApplyCursor(browser, actions.visibility);
    if (actions.arm_idle_timer)
    {
        browser.cursor_timer = g_timeout_add(actions.idle_timer_delay, CursorIdle, data);
    }
    return G_SOURCE_REMOVE;
}

// Only one slideshow window can have keyboard focus. Use live windows during monitor teardown.
template <typename Action>
void ForOtherScreens(GtkWindow* window, Action action)
{
    auto* app = gtk_window_get_application(window);
    auto* owner = State(window).owner;
    if (!app || (!owner && !State(window).monitors))
    {
        return;
    }
    auto* primary = owner ? owner : window;
    for (auto* item = gtk_application_get_windows(app); item; item = item->next)
    {
        auto* other = static_cast<Browser*>(g_object_get_data(G_OBJECT(item->data), "browser"));
        if (other && item->data != window && (item->data == primary || other->owner == primary))
        {
            action(GTK_WINDOW(item->data));
        }
    }
}

void UpdateCursor(GtkWindow* window)
{
    auto& browser = State(window);
    bool focused = gtk_window_is_active(window);
    if (!focused && browser.pointer_inside)
    {
        ForOtherScreens(window, [&](GtkWindow* other) { focused |= gtk_window_is_active(other); });
    }
    const bool enabled = browser.pointer_inside && focused &&
                         browser.drag_fullscreen == DragFullscreen::None &&
                         !gtk_widget_get_visible(GTK_WIDGET(browser.menu)) &&
                         GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay));
    ApplyCursor(browser, browser.cursor.SetAutoHideEnabled(enabled));
    if (!enabled)
    {
        g_clear_handle_id(&browser.cursor_timer, g_source_remove);
        return;
    }
    const auto actions = browser.cursor.OnActivity(g_get_monotonic_time());
    ApplyCursor(browser, actions.visibility);
    if (actions.arm_idle_timer)
    {
        browser.cursor_timer = g_timeout_add(CursorIdlePolicy::kTimeoutMilliseconds, CursorIdle, window);
    }
}

void SetContent(GtkWindow* window, GtkWidget* child)
{
    auto& browser = State(window);
    const bool was_picture = GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay));
    gtk_overlay_set_child(browser.overlay, child);
    // Replacing one slide with the next is not pointer activity.
    if (was_picture != GTK_IS_PICTURE(child))
    {
        UpdateCursor(window);
    }
    UpdatePathOverlay(browser);
}

void ShowError(GtkWindow* window, const char* message)
{
    auto* label = gtk_label_new(ErrorText(message));
    gtk_label_set_wrap(GTK_LABEL(label), true);
    SetContent(window, label);
}

void UpdateTitle(GtkWindow* window)
{
    auto& browser = State(window);
    const auto& path = browser.view->screens[browser.index].current_path;
    g_autoptr(GFile) file = g_file_new_for_path(path.ToNativeString().c_str());
    g_autofree char* name = g_file_get_parse_name(file);
    const auto& show = browser.view->slideshow;
    if (show.running())
    {
        const char* mode = show.random() ? Text(Messages::RandomShow) : Text(Messages::StatsRowSlideshow);
        if (browser.monitors)
        {
            mode = show.random() ? Text(Messages::MultiRandom) : Text(Messages::Multi);
        }
        g_autofree char* title = g_strdup_printf("%s (%u ms) — %s", mode, show.interval(), name);
        gtk_window_set_title(window, title);
        return;
    }
    gtk_window_set_title(window, name);
}

ImageSize MonitorTargetSize(GdkMonitor* monitor)
{
    if (!monitor)
    {
        return {};
    }
    GdkRectangle geometry{};
    gdk_monitor_get_geometry(monitor, &geometry);
    if (geometry.width <= 0 || geometry.height <= 0)
    {
        return {};
    }
#if GTK_CHECK_VERSION(4, 14, 0)
    const double scale = gdk_monitor_get_scale(monitor);
    if (scale > 0.0)
    {
        return {std::max(1, static_cast<int>(std::lround(geometry.width * scale))),
                std::max(1, static_cast<int>(std::lround(geometry.height * scale)))};
    }
#endif
    const int scale_factor = std::max(1, gdk_monitor_get_scale_factor(monitor));
    return {geometry.width * scale_factor, geometry.height * scale_factor};
}

void SyncTargetSize(GtkWindow* window)
{
    auto& screen = State(window);
    auto& primary = screen.owner ? State(screen.owner) : screen;
    // Coalesce geometry and scale notifications after fullscreen placement and controller publication.
    if (!primary.target_idle)
    {
        primary.target_idle = g_idle_add([](gpointer data) -> gboolean {
            auto& browser = *static_cast<Browser*>(data);
            browser.target_idle = 0;
            browser.controller->RefreshTargets();
            return G_SOURCE_REMOVE;
        }, &primary);
    }
}

void AssignMonitor(GtkWindow* window, GdkMonitor* monitor)
{
    // The compositor may report the primary monitor until fullscreen placement completes.
    g_set_object(&State(window).assigned_monitor, monitor);
    auto changed = +[](GObject*, GParamSpec*, gpointer data) { SyncTargetSize(GTK_WINDOW(data)); };
    g_signal_connect_object(monitor, "notify::geometry", G_CALLBACK(changed), window, G_CONNECT_DEFAULT);
#if GTK_CHECK_VERSION(4, 14, 0)
    g_signal_connect_object(monitor, "notify::scale", G_CALLBACK(changed), window, G_CONNECT_DEFAULT);
#else
    g_signal_connect_object(monitor, "notify::scale-factor", G_CALLBACK(changed), window, G_CONNECT_DEFAULT);
#endif
    gtk_window_fullscreen_on_monitor(window, monitor);
}

void StartScreens(GtkWindow* window)
{
    auto& browser = State(window);
    auto* display = gtk_widget_get_display(GTK_WIDGET(window));
    auto* current = gdk_display_get_monitor_at_surface(display, gtk_native_get_surface(GTK_NATIVE(window)));
    browser.monitors = gdk_display_get_monitors(display);
    browser.screens.push_back(window);
    const auto count = g_list_model_get_n_items(browser.monitors);
    for (guint i = 0; i < count; ++i)
    {
        g_autoptr(GdkMonitor) monitor = GDK_MONITOR(g_list_model_get_item(browser.monitors, i));
        if (monitor == current || (!current && i == 0))
        {
            AssignMonitor(window, monitor);
            continue;
        }
        auto* screen = CreateWindow(G_APPLICATION(gtk_window_get_application(window)), window);
        State(screen).index = browser.screens.size();
        browser.screens.push_back(screen);
        AssignMonitor(screen, monitor);
        gtk_window_present(screen);
    }
    browser.monitor_handler = g_signal_connect(
        browser.monitors, "items-changed",
        G_CALLBACK(+[](GListModel*, guint, guint, guint, gpointer data) {
            auto* primary = GTK_WINDOW(data);
            State(primary).controller->Dispatch(AppCommand::StopSlideshow);
        }), window);
}

ImageSize TargetSizeForWindow(GtkWindow* window)
{
    if (auto* assigned = State(window).assigned_monitor)
    {
        return MonitorTargetSize(assigned);
    }
    auto* widget = GTK_WIDGET(window);
    auto* display = gtk_widget_get_display(widget);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    GdkMonitor* monitor = (display && surface) ? gdk_display_get_monitor_at_surface(display, surface) : nullptr;
    if (const auto size = MonitorTargetSize(monitor); size.width > 0 && size.height > 0)
    {
        return size;
    }
    if (display)
    {
        auto* monitors = gdk_display_get_monitors(display);
        if (monitors && g_list_model_get_n_items(monitors) > 0)
        {
            g_autoptr(GdkMonitor) first = GDK_MONITOR(g_list_model_get_item(monitors, 0));
            if (const auto size = MonitorTargetSize(first); size.width > 0 && size.height > 0)
            {
                return size;
            }
        }
    }
    const int width = gtk_widget_get_width(widget);
    const int height = gtk_widget_get_height(widget);
    if (width > 0 && height > 0)
    {
#if GTK_CHECK_VERSION(4, 12, 0)
        const double scale = surface ? gdk_surface_get_scale(surface) : 0.0;
        if (scale > 0.0)
        {
            return {std::max(1, static_cast<int>(std::lround(width * scale))),
                    std::max(1, static_cast<int>(std::lround(height * scale)))};
        }
#endif
        const int scale_factor = std::max(1, gtk_widget_get_scale_factor(widget));
        return {width * scale_factor, height * scale_factor};
    }
    return {1920, 1080};
}

void SetPictureScale(GtkWindow* window, GtkPicture* picture, GdkTexture* texture)
{
    // The decoder works in physical pixels. GtkPicture interprets intrinsic sizes in logical units.
    double scale = gtk_widget_get_scale_factor(GTK_WIDGET(window));
#if GTK_CHECK_VERSION(4, 12, 0)
    if (auto* surface = gtk_native_get_surface(GTK_NATIVE(window)))
    {
        scale = gdk_surface_get_scale(surface);
    }
#endif
    if (scale <= 1.0)
    {
        gtk_picture_set_paintable(picture, GDK_PAINTABLE(texture));
        return;
    }

    const auto width = static_cast<float>(gdk_texture_get_width(texture) / scale);
    const auto height = static_cast<float>(gdk_texture_get_height(texture) / scale);
    graphene_rect_t bounds;
    graphene_rect_init(&bounds, 0, 0, width, height);
    auto* snapshot = gtk_snapshot_new();
    gtk_snapshot_append_texture(snapshot, texture, &bounds);
    g_autoptr(GdkPaintable) paintable = gtk_snapshot_free_to_paintable(snapshot, &bounds.size);
    gtk_picture_set_paintable(picture, paintable);
}

bool PresentMappedFrame(GtkWindow* window, const StoredFrameHandle& frame, GError** error)
{
    auto mapped = frame.MapReadOnly();
    if (!mapped)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, mapped.Error().message.c_str());
        return false;
    }
    auto* lease = new PixelBufferLease(std::move(mapped).Value());
    g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(
        lease->data(), lease->size(), [](gpointer ptr) { delete static_cast<PixelBufferLease*>(ptr); }, lease);
    const auto format = frame.format == PixelFormat::Bgr8 ? GDK_MEMORY_B8G8R8 : GDK_MEMORY_R8G8B8A8;
    g_autoptr(GdkTexture) texture = gdk_memory_texture_new(frame.width, frame.height, format, bytes, frame.stride);
    auto* picture = gtk_picture_new();
    g_object_set_data_full(G_OBJECT(picture), "frame-texture", g_object_ref(texture), g_object_unref);
    SetPictureScale(window, GTK_PICTURE(picture), texture);
    gtk_widget_add_css_class(picture, "imgvw-canvas");
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_SCALE_DOWN);
    SetContent(window, picture);
    return true;
}

void Browser::Initialize(GtkWindow* primary)
{
    window = primary;
    AppController::Services services{
        *this, *this, *this, std::make_shared<Dispatcher>(),
        [this]() -> FrameCache& { return *Cache(); },
        [this](std::size_t i) { return TargetSizeForWindow(Screen(i)); },
        [this](auto snapshot) { Present(std::move(snapshot)); }};
    controller = std::make_shared<AppController>(std::move(services), settings.interval);
    view = controller->Snapshot();
}

void PresentStatus(GtkWindow* target)
{
    auto& browser = State(target);
    const auto& state = browser.view;
    const auto& screen = state->screens[browser.index];
    switch (screen.state)
    {
    case ScreenState::Scanning:
        if (state->recursive)
        {
            ShowWelcome(target, Text(Messages::EmptySearchingSubfolders));
        }
        else
        {
            SetContent(target, gtk_label_new(Text(Messages::Finding)));
        }
        break;
    case ScreenState::NoImages:
        ShowWelcome(target, state->recursive ? Text(Messages::EmptyNoImagesSubfolders)
                                             : Text(Messages::EmptyNoImages));
        break;
    case ScreenState::Loading:
        if (!state->slideshow.running() || !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
        {
            SetContent(target, gtk_label_new(Text(Messages::Loading)));
        }
        break;
    case ScreenState::Error:
        if (state->sequential.total)
        {
            g_autofree char* name = g_filename_display_basename(screen.current_path.ToNativeString().c_str());
            g_autofree char* message = g_strdup_printf("%s\n%s", name, ErrorText(screen.error.c_str()));
            ShowError(target, message);
        }
        else
        {
            ShowWelcome(target, ErrorText(screen.error.c_str()));
        }
        break;
    case ScreenState::Empty:
        ShowWelcome(target, Text(Messages::Welcome));
        break;
    case ScreenState::Ready:
        break;
    }
}

void Browser::Present(std::shared_ptr<const AppViewState> state)
{
    const auto previous = view;
    // Independent windows keep their own timers. Only an actual adjustment changes the next window's default.
    if (previous->slideshow.interval() != state->slideshow.interval())
    {
        settings.interval = state->slideshow.interval();
    }
    view = state;
    if (state->close_requested)
    {
        gtk_window_close(window);
        return;
    }
    if (state->multi && !monitors)
    {
        was_fullscreen = gtk_window_is_fullscreen(window);
        StartScreens(window);
    }
    else if (!state->multi && monitors)
    {
        CloseScreens();
    }
    for (std::size_t i = 0; i < state->screens.size(); ++i)
    {
        auto* target = Screen(i);
        auto& browser = State(target);
        browser.view = state;
        const auto& screen = state->screens[i];
        UpdatePathOverlay(browser);
        if (screen.state == ScreenState::Empty)
        {
            continue;
        }
        UpdateTitle(target);
        if (i < previous->screens.size() && screen.generation == previous->screens[i].generation &&
            screen.state == previous->screens[i].state)
        {
            continue;
        }
        if (screen.state == ScreenState::Ready)
        {
            g_autoptr(GError) error = nullptr;
            if (!PresentMappedFrame(target, *screen.frame, &error))
            {
                ShowError(target, error->message);
            }
        }
        else
        {
            PresentStatus(target);
        }
    }
    if (refresh && !state->scanning)
    {
        RefreshDiagnostics(window);
    }
    if (!state->scan_error.empty() && state->sequential.total)
    {
        gtk_window_set_title(window, ErrorText(state->scan_error.c_str()));
    }
}

// The worker only sends paths. Consume one batch per main-loop turn so input and paints can run between batches.
struct ScanJob
{
    IFileSystem::ScanRequest request;
    IFileSystem::Receive receive;
    std::mutex mutex;
    std::deque<IFileSystem::ScanResult> pending;
};

gboolean DeliverScan(gpointer data)
{
    auto* task = G_TASK(data);
    auto& job = *static_cast<ScanJob*>(g_task_get_task_data(task));
    if (g_cancellable_is_cancelled(g_task_get_cancellable(task)))
    {
        return G_SOURCE_REMOVE;
    }
    std::unique_lock lock(job.mutex);
    auto result = std::move(job.pending.front());
    job.pending.pop_front();
    const bool more = !job.pending.empty();
    lock.unlock();
    job.receive(std::move(result));
    return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

void PostScan(GTask* task, IFileSystem::ScanResult result)
{
    auto& job = *static_cast<ScanJob*>(g_task_get_task_data(task));
    std::lock_guard lock(job.mutex);
    job.pending.push_back(std::move(result));
    if (job.pending.size() == 1)
    {
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, DeliverScan, g_object_ref(task), g_object_unref);
    }
}

void ScanFolder(GTask* task, gpointer, gpointer data, GCancellable* cancel)
{
    using ScanResult = IFileSystem::ScanResult;
    auto& request = static_cast<ScanJob*>(data)->request;
    try
    {
        Folder folder;
        IFileSystem::ScanBatch batch;
        bool first = true;
        const auto found = [&](PlatformPath path) {
            batch.paths.push_back(std::move(path));
            if (first || batch.paths.size() >= 256)
            {
                PostScan(task, ScanResult::Success(std::move(batch)));
                batch = {};
                first = false;
            }
        };
        g_autoptr(GError) error = nullptr;
        const bool ok = request.recursive
                            ? folder.ScanSubfolders(std::move(request.subfolders), cancel, &error, found)
                            : folder.Scan(request.path.ToNativeString().c_str(), cancel, &error, false, found);
        if (ok)
        {
            batch.complete = true;
            batch.subfolders = std::move(folder.subfolders);
            batch.incomplete_tree = folder.incomplete;
            PostScan(task, ScanResult::Success(std::move(batch)));
        }
        else if (!g_cancellable_is_cancelled(cancel))
        {
            PostScan(task, ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::IoFailure, error->code,
                                                error->message}));
        }
    }
    catch (const std::exception&)
    {
        PostScan(task, ScanResult::Failure({ErrorDomain::FileSystem, ErrorCode::IoFailure, 0,
                                            "Could not build the image list."}));
    }
    g_task_return_boolean(task, true);
}

void Browser::Scan(ScanRequest request, Receive receive)
{
    scan = g_cancellable_new();
    g_autoptr(GTask) task = g_task_new(nullptr, scan, nullptr, nullptr);
    g_task_set_task_data(task, new ScanJob{std::move(request), std::move(receive), {}, {}},
                         [](gpointer data) { delete static_cast<ScanJob*>(data); });
    g_task_run_in_thread(task, ScanFolder);
}

void FlushPendingOpen(GtkWindow* window)
{
    auto& browser = State(window);
    g_clear_handle_id(&browser.pending_open_timer, g_source_remove);
    if (browser.pending_open.empty())
    {
        return;
    }
    auto path = std::move(browser.pending_open);
    browser.pending_open.clear();
    browser.controller->Open(std::move(path));
}

gboolean FlushPendingOpenTimeout(gpointer data)
{
    auto* window = GTK_WINDOW(data);
    State(window).pending_open_timer = 0;
    FlushPendingOpen(window);
    return G_SOURCE_REMOVE;
}

void Load(GtkWindow* window, GFile* file)
{
    g_autofree char* path = g_file_get_path(file);
    if (!path)
    {
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("%s", Text(Messages::Local));
        gtk_alert_dialog_show(alert, window);
        return;
    }
    auto& browser = State(window);
    auto* display = gtk_widget_get_display(GTK_WIDGET(window));
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (display && surface && gdk_display_get_monitor_at_surface(display, surface) != nullptr)
    {
        g_clear_handle_id(&browser.pending_open_timer, g_source_remove);
        browser.pending_open.clear();
        browser.controller->Open(path);
        return;
    }
    // Wait briefly for the compositor to report the initial monitor so startup decodes at the active display size.
    browser.pending_open = path;
    g_clear_handle_id(&browser.pending_open_timer, g_source_remove);
    browser.pending_open_timer = g_timeout_add(150, FlushPendingOpenTimeout, window);
}

gboolean DropFiles(GtkDropTarget*, const GValue* value, double, double, gpointer data)
{
    auto* target = GTK_WINDOW(data);
    auto* window = State(target).owner ? State(target).owner : target;
    auto& browser = State(window);
    if (browser.view->removing)
    {
        return false;
    }

    GFile* file = nullptr;
    if (G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST))
    {
        auto* list = static_cast<GdkFileList*>(g_value_get_boxed(value));
        const auto* files = list ? gdk_file_list_get_files(list) : nullptr;
        if (files && !files->next)
        {
            file = G_FILE(files->data);
        }
    }
    else if (G_VALUE_HOLDS(value, G_TYPE_FILE))
    {
        file = G_FILE(g_value_get_object(value));
    }

    if (!file || !g_file_is_native(file))
    {
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("%s", Text(Messages::DropLocal));
        gtk_alert_dialog_show(alert, target);
        return false;
    }

    // Loading stops multi-monitor playback and can destroy the window that received the drop.
    g_autoptr(GFile) selected = G_FILE(g_object_ref(file));
    Load(window, selected);
    return true;
}

template <typename Action>
void ForEachScreen(Browser& primary, Action action)
{
    action(primary);
    for (std::size_t i = 1; i < primary.screens.size(); ++i)
    {
        action(State(primary.screens[i]));
    }
}

void SetFormattedLabel(GtkLabel* label, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    g_autofree char* text = g_strdup_vprintf(format, args);
    va_end(args);
    gtk_label_set_text(label, text);
}

void EnsureTargetRows(DiagnosticsOverlay& diag, std::size_t count);

gboolean RefreshDiagnostics(gpointer data)
{
    auto& browser = State(GTK_WINDOW(data));
    const auto stats = browser.cache ? browser.cache->Snapshot() : FrameCache::Statistics{};
    const auto free_bytes = browser.cache ? browser.cache->LastFreeBytes() : std::nullopt;
    const bool french = CurrentLanguage() == UiLanguage::French;
    const auto percent_suffix = french ? "\u00A0%" : "%";
    g_autofree char* size = g_format_size_full(stats.bytes, G_FORMAT_SIZE_IEC_UNITS);
    const auto average = OverlayStatistics::AverageMilliseconds(stats.decode_us, stats.decoded, french);
    const auto& view = *browser.view;
    const bool has_folder = view.sequential.total > 0;
    const bool slideshow_running = view.slideshow.running();
    const auto cycle = browser.controller->SlideProgress();
    const auto percent = OverlayStatistics::Percent(cycle.position, cycle.total);
    const auto seconds = OverlayStatistics::Seconds(view.slideshow.interval(), french);

    auto targets = stats.targets;
    const auto ensure_target = [&targets](ImageSize target) {
        if (target.width <= 0 || target.height <= 0)
        {
            return;
        }
        const auto exists = std::any_of(targets.begin(), targets.end(), [target](const auto& item) {
            return item.target.width == target.width && item.target.height == target.height;
        });
        if (!exists)
        {
            targets.push_back({target});
        }
    };
    const std::size_t screen_count = browser.screens.empty() ? 1 : browser.screens.size();
    for (std::size_t i = 0; i < screen_count; ++i)
    {
        ImageSize target{};
        if (i < view.screens.size())
        {
            target = view.screens[i].target;
        }
        if (target.width <= 0 || target.height <= 0)
        {
            target = TargetSizeForWindow(browser.Screen(i));
        }
        ensure_target(target);
    }
    std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) {
        if (a.target.width != b.target.width)
        {
            return a.target.width < b.target.width;
        }
        return a.target.height < b.target.height;
    });

    ForEachScreen(browser, [&](Browser& screen) {
        auto& diag = screen.diagnostics;
        gtk_widget_set_visible(diag.folder_row_label, has_folder);
        gtk_widget_set_visible(GTK_WIDGET(diag.folder_position), has_folder);
        gtk_widget_set_visible(GTK_WIDGET(diag.folder_total), has_folder);
        if (has_folder)
        {
            const auto folder = browser.controller->FolderProgress(screen.index);
            SetFormattedLabel(diag.folder_position, "%zu", folder.position);
            SetFormattedLabel(diag.folder_total, "/ %zu", view.sequential.total);
        }

        gtk_widget_set_visible(diag.slideshow_row_label, slideshow_running);
        gtk_widget_set_visible(diag.slideshow_row_box, slideshow_running);
        if (slideshow_running)
        {
            gtk_label_set_text(diag.slideshow_mode, Text(view.slideshow.random() ? Messages::StatsModeRandomShort
                                                                                 : Messages::StatsModeSequentialShort));
            SetFormattedLabel(diag.slideshow_position, "%zu", cycle.position);
            SetFormattedLabel(diag.slideshow_total, "/ %zu", cycle.total);
            SetFormattedLabel(diag.slideshow_percent, "%u%s", percent, percent_suffix);
            gtk_label_set_text(diag.slideshow_interval, seconds.c_str());
        }

        SetFormattedLabel(diag.cache_frames, "%zu", stats.frames);
        gtk_label_set_text(diag.cache_bytes, size);
        SetFormattedLabel(diag.cache_hits, "%" G_GUINT64_FORMAT, stats.hits);

        gtk_widget_set_visible(GTK_WIDGET(diag.cache_free), free_bytes.has_value());
        if (free_bytes)
        {
            g_autofree char* available = g_format_size_full(*free_bytes, G_FORMAT_SIZE_IEC_UNITS);
            SetFormattedLabel(diag.cache_free, "·  %s %s", available, Text(Messages::StatsUnitFree));
        }

        SetFormattedLabel(diag.preload_decoded, "%" G_GUINT64_FORMAT, stats.preloaded);
        SetFormattedLabel(diag.preload_active, "%zu", stats.preloading);
        SetFormattedLabel(diag.preload_queued, "%zu", stats.queued);

        SetFormattedLabel(diag.loading_busy, "%zu/%zu", stats.busy, browser.cache ? browser.cache->WorkerCount() : 0);
        SetFormattedLabel(diag.loading_decoded, "%" G_GUINT64_FORMAT, stats.decoded);
        SetFormattedLabel(diag.loading_failed, "%" G_GUINT64_FORMAT, stats.failed);
        gtk_label_set_text(diag.loading_avg, average.c_str());

        EnsureTargetRows(diag, targets.size());
        for (std::size_t i = 0; i < diag.target_rows.size(); ++i)
        {
            auto& row = diag.target_rows[i];
            const bool visible = i < targets.size();
            for (auto* widget : row.widgets)
            {
                gtk_widget_set_visible(widget, visible);
            }
            if (visible)
            {
                const auto& target = targets[i];
                const auto total = OverlayStatistics::TargetTotal(view.sequential.total, target.frames, target.loading,
                                                                  target.queued, target.failed);
                const auto target_percent = OverlayStatistics::Percent(target.frames, total);
                g_autofree char* target_size = g_format_size_full(target.bytes, G_FORMAT_SIZE_IEC_UNITS);
                SetFormattedLabel(row.resolution, "%d \xC3\x97 %d", target.target.width, target.target.height);
                SetFormattedLabel(row.percent, "%u%s", target_percent, percent_suffix);
                SetFormattedLabel(row.frames, "%zu", target.frames);
                SetFormattedLabel(row.loading, "%zu", target.loading);
                SetFormattedLabel(row.queued, "%zu", target.queued);
                SetFormattedLabel(row.failed, "%zu", target.failed);
                gtk_label_set_text(row.bytes, target_size);
            }
        }

        std::string item_text;
        if (has_folder && screen.index < view.screens.size())
        {
            const auto& screen_view = view.screens[screen.index];
            if (screen_view.state == ScreenState::Ready || screen_view.state == ScreenState::Loading ||
                screen_view.state == ScreenState::Error)
            {
                item_text = FormatItemOverlay(screen_view);
                if (screen_view.state == ScreenState::Error && !screen_view.error.empty())
                {
                    item_text += "\n";
                    item_text += ErrorText(screen_view.error.c_str());
                }
            }
        }
        if (!view.scan_error.empty())
        {
            if (!item_text.empty())
            {
                item_text += "\n";
            }
            item_text += ErrorText(view.scan_error.c_str());
        }
        gtk_label_set_text(diag.item_label, item_text.c_str());
        gtk_widget_set_visible(GTK_WIDGET(diag.item_label), !item_text.empty());
    });
    return G_SOURCE_CONTINUE;
}

void SetDiagnostics(GtkWindow* window, bool visible)
{
    auto* primary = State(window).owner ? State(window).owner : window;
    auto& browser = State(primary);
    if (visible == (browser.refresh != 0))
    {
        return;
    }
    if (visible)
    {
        browser.controller->Dispatch(AppCommand::DismissPathForDiagnostics);
        RefreshDiagnostics(primary);
        browser.refresh = g_timeout_add(250, RefreshDiagnostics, primary);
    }
    else
    {
        g_clear_handle_id(&browser.refresh, g_source_remove);
    }
    ForEachScreen(browser, [visible](Browser& screen) {
        gtk_widget_set_visible(screen.diagnostics.root, visible);
    });
}

void ActiveChanged(GtkWindow* window, GParamSpec*, gpointer)
{
    UpdateCursor(window);
    ForOtherScreens(window, [](GtkWindow* other) {
        if (State(other).pointer_inside)
        {
            UpdateCursor(other);
        }
    });
    if (!gtk_window_is_active(window))
    {
        State(window).diagnostic_keys = 0;
        State(window).space_pressed = false;
        SetDiagnostics(window, false);
    }
}

bool UpdateDiagnosticKeys(GtkWindow* window, guint key, GdkModifierType modifiers, bool pressed)
{
    unsigned bit{};
    switch (key)
    {
    case GDK_KEY_Control_L:
        bit = 1;
        break;
    case GDK_KEY_Control_R:
        bit = 2;
        break;
    case GDK_KEY_Alt_L:
        bit = 4;
        break;
    case GDK_KEY_Alt_R:
        bit = 8;
        break;
    default:
        return false;
    }

    // GDK may include the released modifier in the event mask. Track both sides independently.
    auto& held = State(window).diagnostic_keys;
    held = pressed ? held | bit : held & ~bit;
    const bool control = (held & 3) || (!(bit & 3) && (modifiers & GDK_CONTROL_MASK));
    const bool alt = (held & 12) || (!(bit & 12) && (modifiers & GDK_ALT_MASK));
    SetDiagnostics(window, control && alt);
    return true;
}

void KeyReleased(GtkEventControllerKey*, guint key, guint, GdkModifierType modifiers, gpointer data)
{
    UpdateDiagnosticKeys(GTK_WINDOW(data), key, modifiers, false);
    if (key == GDK_KEY_space)
    {
        State(GTK_WINDOW(data)).space_pressed = false;
    }
    if (key == GDK_KEY_Delete)
    {
        State(GTK_WINDOW(data)).delete_pressed = false;
    }
}

void FinishFullscreenDrag(GtkWindow* window)
{
    auto& browser = State(window);
    if (browser.drag_fullscreen == DragFullscreen::None)
    {
        return;
    }
    browser.drag_fullscreen = DragFullscreen::None;
    UpdateCursor(window);
    if (!browser.owner && !browser.monitors && gtk_window_get_application(window) && !gtk_window_is_fullscreen(window))
    {
        gtk_window_fullscreen(window);
    }
}

void DragUpdate(GtkGestureDrag* gesture, double offset_x, double offset_y, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
    if (browser.drag_fullscreen != DragFullscreen::None || browser.owner || browser.monitors ||
        browser.view->removing || !gtk_window_is_fullscreen(window) || gtk_widget_get_visible(GTK_WIDGET(browser.menu)) ||
        !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
    {
        return;
    }
    auto* display = gtk_widget_get_display(GTK_WIDGET(window));
    if (!display || g_list_model_get_n_items(gdk_display_get_monitors(display)) <= 1)
    {
        return;
    }
    if (!gtk_drag_check_threshold(GTK_WIDGET(window), 0, 0, static_cast<int>(offset_x), static_cast<int>(offset_y)))
    {
        return;
    }
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!surface || !GDK_IS_TOPLEVEL(surface))
    {
        return;
    }
    double start_x{};
    double start_y{};
    gtk_gesture_drag_get_start_point(gesture, &start_x, &start_y);
    auto* device = gtk_gesture_get_device(GTK_GESTURE(gesture));
    const auto timestamp = gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(gesture));

    browser.drag_fullscreen = DragFullscreen::Starting;
    UpdateCursor(window);
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    gtk_window_unfullscreen(window);
    gdk_toplevel_begin_move(GDK_TOPLEVEL(surface), device, GDK_BUTTON_PRIMARY, start_x + offset_x, start_y + offset_y,
                            timestamp);
}

void DragEnd(GtkGestureDrag*, double, double, gpointer data)
{
    FinishFullscreenDrag(GTK_WINDOW(data));
}

void MotionLeave(GtkEventControllerMotion*, gpointer data)
{
    auto& browser = State(GTK_WINDOW(data));
    browser.pointer_inside = false;
    UpdateCursor(GTK_WINDOW(data));
    if (browser.drag_fullscreen == DragFullscreen::Starting)
    {
        browser.drag_fullscreen = DragFullscreen::Moving;
    }
}

void MotionEnterOrMove(GtkEventControllerMotion* controller, double, double, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
    browser.pointer_inside = true;
    UpdateCursor(window);
    if (browser.drag_fullscreen != DragFullscreen::Moving)
    {
        return;
    }
    const auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    if ((state & GDK_BUTTON1_MASK) == 0)
    {
        FinishFullscreenDrag(window);
    }
}

void SurfaceMonitorChanged(GdkSurface*, GdkMonitor*, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    if (!State(window).pending_open.empty())
    {
        FlushPendingOpen(window);
        return;
    }
    SyncTargetSize(window);
}

void SurfaceScaleChanged(GObject*, GParamSpec*, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    if (!State(window).pending_open.empty())
    {
        return;
    }
    // Moving between displays can change scale without changing the physical decode target.
    auto* child = gtk_overlay_get_child(State(window).overlay);
    if (GTK_IS_PICTURE(child))
    {
        if (auto* texture = static_cast<GdkTexture*>(g_object_get_data(G_OBJECT(child), "frame-texture")))
        {
            SetPictureScale(window, GTK_PICTURE(child), texture);
        }
    }
    SyncTargetSize(window);
}

void WindowRealized(GtkWidget* widget, gpointer)
{
    auto* window = GTK_WINDOW(widget);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!surface)
    {
        return;
    }
    g_signal_connect_object(surface, "enter-monitor", G_CALLBACK(SurfaceMonitorChanged), window, G_CONNECT_DEFAULT);
#if GTK_CHECK_VERSION(4, 12, 0)
    g_signal_connect_object(surface, "notify::scale", G_CALLBACK(SurfaceScaleChanged), window, G_CONNECT_DEFAULT);
#else
    g_signal_connect_object(surface, "notify::scale-factor", G_CALLBACK(SurfaceScaleChanged), window, G_CONNECT_DEFAULT);
#endif
}

void FullscreenChanged(GObject* object, GParamSpec*, gpointer)
{
    auto* window = GTK_WINDOW(object);
    if (!gtk_window_is_fullscreen(window))
    {
        return;
    }
    SyncTargetSize(window);
}

void PrimaryClick(GtkGestureClick* gesture, int n_press, double, double, gpointer data)
{
    UpdateCursor(GTK_WINDOW(data));
    if (n_press != 2)
    {
        return;
    }
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
    if (browser.owner || browser.monitors || browser.view->removing ||
        gtk_widget_get_visible(GTK_WIDGET(browser.menu)) || !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
    {
        return;
    }
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    if (gtk_window_is_fullscreen(window))
    {
        gtk_window_unfullscreen(window);
    }
    else
    {
        gtk_window_fullscreen(window);
    }
}

gboolean CloseWindow(GtkWindow* window, gpointer)
{
    auto& browser = State(window);
    if (browser.owner)
    {
        auto& primary = State(browser.owner);
        const auto index = browser.index;
        if (primary.screens.size() <= 2)
        {
            primary.controller->CloseSecondary(index);
            return true;
        }
        g_signal_handlers_disconnect_by_data(browser.assigned_monitor, window);
        g_clear_object(&browser.assigned_monitor);
        primary.screens.erase(primary.screens.begin() + index);
        for (std::size_t i = index; i < primary.screens.size(); ++i)
        {
            State(primary.screens[i]).index = i;
        }
        primary.controller->CloseSecondary(index);
        return false;
    }
    browser.drag_fullscreen = DragFullscreen::None;
    browser.controller->Shutdown();
    browser.CloseScreens();
    return false;
}

void EnsureViewerStyle(GdkDisplay* display)
{
    if (!g_object_get_data(G_OBJECT(display), "imgvw-viewer-style"))
    {
        // Breeze's negative slider margins otherwise yield a negative minimum size in GtkPopoverMenu.
        auto* style = gtk_css_provider_new();
        constexpr auto kViewerCss =
            ".imgvw-canvas { background: black; }"
            ".imgvw-menu scrollbar.vertical slider { min-width: 8px; }"
            ".imgvw-menu scrollbar.horizontal slider { min-height: 8px; }"
            ".imgvw-overlay { background: rgba(0, 0, 0, 0.502); color: #b4b4b4;"
            " border: 1px solid #5a5a5a; padding: 6px 8px; font-variant-numeric: tabular-nums; }";
#if GTK_CHECK_VERSION(4, 12, 0)
        gtk_css_provider_load_from_string(style, kViewerCss);
#else
        gtk_css_provider_load_from_data(style, kViewerCss, -1);
#endif
        gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(style),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_set_data_full(G_OBJECT(display), "imgvw-viewer-style", style, g_object_unref);
    }
}

GtkLabel* CreateNumberLabel(int width_chars)
{
    auto* label = GTK_LABEL(gtk_label_new("0"));
    gtk_label_set_width_chars(label, width_chars);
    gtk_label_set_xalign(label, 1.0f);
    gtk_widget_set_halign(GTK_WIDGET(label), GTK_ALIGN_END);
    return label;
}

GtkWidget* CreateTextLabel(const char* text, int margin_start = 0, int margin_end = 0)
{
    auto* label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    if (margin_start)
    {
        gtk_widget_set_margin_start(label, margin_start);
    }
    if (margin_end)
    {
        gtk_widget_set_margin_end(label, margin_end);
    }
    return label;
}

void EnsureTargetRows(DiagnosticsOverlay& diag, std::size_t count)
{
    while (diag.target_rows.size() < count)
    {
        const int row_index = 1 + static_cast<int>(diag.target_rows.size());
        DiagnosticsTargetRow row;
        row.resolution = GTK_LABEL(CreateTextLabel(""));
        row.percent = CreateNumberLabel(5);
        row.frames = CreateNumberLabel(5);
        row.loading = CreateNumberLabel(5);
        row.queued = CreateNumberLabel(5);
        row.failed = CreateNumberLabel(5);
        row.bytes = CreateNumberLabel(9);
        row.widgets = {GTK_WIDGET(row.resolution), GTK_WIDGET(row.percent), GTK_WIDGET(row.frames),
                       GTK_WIDGET(row.loading), GTK_WIDGET(row.queued), GTK_WIDGET(row.failed), GTK_WIDGET(row.bytes)};
        int column = 0;
        for (auto* cell : row.widgets)
        {
            gtk_grid_attach(diag.targets, cell, column++, row_index, 1, 1);
        }
        diag.target_rows.push_back(std::move(row));
    }
}

DiagnosticsOverlay CreateDiagnosticsOverlay()
{
    DiagnosticsOverlay diag;
    auto* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    diag.root = root;
    gtk_widget_set_halign(root, GTK_ALIGN_START);
    gtk_widget_set_valign(root, GTK_ALIGN_START);
    gtk_widget_set_margin_start(root, 16);
    gtk_widget_set_margin_top(root, 16);
    gtk_widget_set_margin_end(root, 16);
    gtk_widget_add_css_class(root, "imgvw-overlay");
    gtk_widget_set_can_target(root, false);
    gtk_widget_set_visible(root, false);

    auto* grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(grid, 2);
    gtk_grid_set_column_spacing(grid, 0);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(grid));

    auto dot = []() { return CreateTextLabel("\xC2\xB7", 8, 8); };

    // Row 0: Folder
    diag.folder_row_label = CreateTextLabel(Text(Messages::StatsRowFolder), 0, 14);
    diag.folder_position = CreateNumberLabel(5);
    diag.folder_total = GTK_LABEL(CreateTextLabel("/ 0", 4));
    gtk_grid_attach(grid, diag.folder_row_label, 0, 0, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.folder_position), 1, 0, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.folder_total), 2, 0, 12, 1);

    // Row 1: Slideshow (shown only while running)
    diag.slideshow_row_label = CreateTextLabel(Text(Messages::StatsRowSlideshow), 0, 14);
    auto* slide_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    diag.slideshow_row_box = slide_box;
    diag.slideshow_mode = GTK_LABEL(CreateTextLabel(Text(Messages::StatsModeSequentialShort)));
    diag.slideshow_position = CreateNumberLabel(5);
    diag.slideshow_total = GTK_LABEL(CreateTextLabel("/ 0", 4));
    diag.slideshow_percent = CreateNumberLabel(4);
    diag.slideshow_interval = CreateNumberLabel(5);
    gtk_box_append(GTK_BOX(slide_box), GTK_WIDGET(diag.slideshow_mode));
    gtk_box_append(GTK_BOX(slide_box), dot());
    gtk_box_append(GTK_BOX(slide_box), GTK_WIDGET(diag.slideshow_position));
    gtk_box_append(GTK_BOX(slide_box), GTK_WIDGET(diag.slideshow_total));
    gtk_box_append(GTK_BOX(slide_box), CreateTextLabel(" (", 2));
    gtk_box_append(GTK_BOX(slide_box), GTK_WIDGET(diag.slideshow_percent));
    gtk_box_append(GTK_BOX(slide_box), CreateTextLabel(")"));
    gtk_box_append(GTK_BOX(slide_box), dot());
    gtk_box_append(GTK_BOX(slide_box), GTK_WIDGET(diag.slideshow_interval));
    gtk_box_append(GTK_BOX(slide_box), CreateTextLabel("s", 4));
    gtk_grid_attach(grid, diag.slideshow_row_label, 0, 1, 1, 1);
    gtk_grid_attach(grid, slide_box, 1, 1, 13, 1);

    // Row 2: Cache
    diag.cache_frames = CreateNumberLabel(5);
    diag.cache_bytes = CreateNumberLabel(9);
    diag.cache_hits = CreateNumberLabel(6);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::StatsRowCache), 0, 14), 0, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_frames), 1, 2, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Frames), 4), 2, 2, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_bytes), 4, 2, 2, 1);
    gtk_grid_attach(grid, dot(), 6, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_hits), 7, 2, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Hits), 4), 8, 2, 1, 1);

    diag.cache_free = GTK_LABEL(CreateTextLabel("", 8));
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_free), 9, 2, 5, 1);

    // Row 3: Preload
    diag.preload_decoded = CreateNumberLabel(5);
    diag.preload_active = CreateNumberLabel(5);
    diag.preload_queued = CreateNumberLabel(6);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Preload), 0, 14), 0, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_decoded), 1, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Decoded), 4), 2, 3, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_active), 4, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Active), 4), 5, 3, 1, 1);
    gtk_grid_attach(grid, dot(), 6, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_queued), 7, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::StatsUnitQueued), 4), 8, 3, 1, 1);

    // Row 4: Loading
    diag.loading_busy = CreateNumberLabel(5);
    diag.loading_decoded = CreateNumberLabel(5);
    diag.loading_failed = CreateNumberLabel(6);
    diag.loading_avg = CreateNumberLabel(6);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::StatsRowLoading), 0, 14), 0, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_busy), 1, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Busy), 4), 2, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_decoded), 4, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Decoded), 4), 5, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 6, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_failed), 7, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Failed), 4), 8, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 9, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_avg), 10, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel(Text(Messages::Average), 4), 11, 4, 1, 1);

    diag.targets = GTK_GRID(gtk_grid_new());
    gtk_grid_set_column_spacing(diag.targets, 14);
    gtk_grid_set_row_spacing(diag.targets, 2);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(diag.targets));
    int column = 0;
    for (const auto heading : {Messages::StatsColSize, Messages::StatsColReady, Messages::StatsColLoaded,
                               Messages::StatsColLoading, Messages::StatsColQueued, Messages::StatsColErrors,
                               Messages::StatsColUsed})
    {
        auto* label = CreateTextLabel(Text(heading));
        gtk_widget_set_halign(label, column == 0 ? GTK_ALIGN_START : GTK_ALIGN_END);
        gtk_grid_attach(diag.targets, label, column++, 0, 1, 1);
    }

    diag.item_label = GTK_LABEL(gtk_label_new(nullptr));
    gtk_label_set_ellipsize(diag.item_label, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_lines(diag.item_label, 3);
    gtk_label_set_wrap(diag.item_label, true);
    gtk_label_set_wrap_mode(diag.item_label, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(diag.item_label, 0.0f);
    gtk_widget_set_halign(GTK_WIDGET(diag.item_label), GTK_ALIGN_START);
    gtk_widget_set_visible(GTK_WIDGET(diag.item_label), false);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(diag.item_label));
    return diag;
}

void RefreshLanguage(GtkWindow* window)
{
    auto& browser = State(window);
    const auto& view = *browser.view;
    if (browser.index >= view.screens.size())
    {
        return;
    }
    if (view.screens[browser.index].state != ScreenState::Empty)
    {
        UpdateTitle(window);
    }
    if (!view.scan_error.empty() && view.sequential.total)
    {
        gtk_window_set_title(window, ErrorText(view.scan_error.c_str()));
    }
    PresentStatus(window);
    UpdatePathOverlay(browser);

    gtk_overlay_remove_overlay(browser.overlay, browser.diagnostics.root);
    browser.diagnostics = CreateDiagnosticsOverlay();
    gtk_overlay_add_overlay(browser.overlay, browser.diagnostics.root);
    auto* primary = browser.owner ? browser.owner : window;
    if (State(primary).refresh)
    {
        RefreshDiagnostics(primary);
        gtk_widget_set_visible(browser.diagnostics.root, true);
    }
}

GtkWindow* CreateWindow(GApplication* app, GtkWindow* owner)
{
    auto* window = GTK_WINDOW(gtk_application_window_new(GTK_APPLICATION(app)));
    EnsureViewerStyle(gtk_widget_get_display(GTK_WIDGET(window)));
    gtk_window_set_default_size(window, 900, 600);
    gtk_window_set_title(window, "ImgVw");
    g_object_set_data_full(G_OBJECT(window), "browser", new Browser,
                           [](gpointer value) { delete static_cast<Browser*>(value); });
    auto& browser = State(window);
    browser.owner = owner;
    if (!owner)
    {
        browser.Initialize(window);
    }
    browser.overlay = GTK_OVERLAY(gtk_overlay_new());
    gtk_window_set_child(window, GTK_WIDGET(browser.overlay));
    auto* label = gtk_label_new(nullptr);
    browser.path_label = GTK_LABEL(label);
    gtk_label_set_wrap(browser.path_label, true);
    gtk_label_set_wrap_mode(browser.path_label, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_ellipsize(browser.path_label, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_lines(browser.path_label, 3);
    gtk_label_set_xalign(browser.path_label, 0.0f);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_valign(label, GTK_ALIGN_START);
    gtk_widget_set_margin_start(label, 16);
    gtk_widget_set_margin_top(label, 16);
    gtk_widget_set_margin_end(label, 16);
    gtk_widget_add_css_class(label, "imgvw-overlay");
    gtk_widget_set_can_target(label, false);
    gtk_widget_set_visible(label, false);
    gtk_overlay_add_overlay(browser.overlay, label);

    browser.diagnostics = CreateDiagnosticsOverlay();
    gtk_overlay_add_overlay(browser.overlay, browser.diagnostics.root);

    browser.menu = GTK_POPOVER_MENU(gtk_popover_menu_new_from_model(nullptr));
    gtk_widget_add_css_class(GTK_WIDGET(browser.menu), "imgvw-menu");
    gtk_popover_set_has_arrow(GTK_POPOVER(browser.menu), false);
    gtk_overlay_add_overlay(browser.overlay, GTK_WIDGET(browser.menu));
    g_signal_connect(browser.menu, "closed", G_CALLBACK(MenuClosed), window);
    auto* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
    g_signal_connect(click, "pressed", G_CALLBACK(RightClick), window);
    gtk_widget_add_controller(GTK_WIDGET(browser.overlay), GTK_EVENT_CONTROLLER(click));
    auto* primary_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(primary_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(primary_click, "pressed", G_CALLBACK(PrimaryClick), window);
    gtk_widget_add_controller(GTK_WIDGET(browser.overlay), GTK_EVENT_CONTROLLER(primary_click));
    auto* drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-update", G_CALLBACK(DragUpdate), window);
    g_signal_connect(drag, "drag-end", G_CALLBACK(DragEnd), window);
    gtk_widget_add_controller(GTK_WIDGET(browser.overlay), GTK_EVENT_CONTROLLER(drag));
    auto* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "leave", G_CALLBACK(MotionLeave), window);
    g_signal_connect(motion, "enter", G_CALLBACK(MotionEnterOrMove), window);
    g_signal_connect(motion, "motion", G_CALLBACK(MotionEnterOrMove), window);
    gtk_widget_add_controller(GTK_WIDGET(window), motion);
    g_signal_connect(window, "realize", G_CALLBACK(WindowRealized), nullptr);
    g_signal_connect(window, "notify::fullscreened", G_CALLBACK(FullscreenChanged), nullptr);

    auto* drop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
    GType types[] = {GDK_TYPE_FILE_LIST, G_TYPE_FILE};
    gtk_drop_target_set_gtypes(drop, types, G_N_ELEMENTS(types));
    g_signal_connect(drop, "drop", G_CALLBACK(DropFiles), window);
    gtk_widget_add_controller(GTK_WIDGET(window), GTK_EVENT_CONTROLLER(drop));

    const auto flags = GTK_EVENT_CONTROLLER_SCROLL_VERTICAL | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE;
    auto* scroll = gtk_event_controller_scroll_new(static_cast<GtkEventControllerScrollFlags>(flags));
    g_signal_connect(scroll, "scroll", G_CALLBACK(Scroll), window);
    gtk_widget_add_controller(GTK_WIDGET(window), scroll);
    g_signal_connect(window, "close-request", G_CALLBACK(CloseWindow), nullptr);
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(window, "notify::is-active", G_CALLBACK(ActiveChanged), nullptr);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(KeyPressed), window);
    g_signal_connect(keys, "key-released", G_CALLBACK(KeyReleased), window);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    return window;
}

} // namespace ImgvwGtk
