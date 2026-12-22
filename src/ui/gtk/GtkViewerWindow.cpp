#include "GtkViewerWindow.h"

#include <cstdarg>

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
        return "[Loading] " + screen.display_path;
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

void UpdatePathOverlay(Browser& browser, bool preserve_during_slideshow = false)
{
    const auto& primary = browser.owner ? State(browser.owner) : browser;
    if (browser.index >= browser.view->screens.size())
    {
        gtk_widget_set_visible(GTK_WIDGET(browser.path_label), false);
        return;
    }
    const auto& screen = browser.view->screens[browser.index];
    const bool has_item = screen.state == ScreenState::Ready || screen.state == ScreenState::Loading ||
                          screen.state == ScreenState::Error;
    if (!has_item)
    {
        gtk_widget_set_visible(GTK_WIDGET(browser.path_label), false);
        return;
    }
    const bool keep_previous = preserve_during_slideshow && screen.state == ScreenState::Loading &&
                               browser.view->slideshow.running() &&
                               GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay));
    if (!keep_previous)
    {
        const auto text = FormatItemOverlay(screen);
        gtk_label_set_text(browser.path_label, text.c_str());
    }
    const char* current = gtk_label_get_text(browser.path_label);
    const bool visible = browser.show_path && !primary.refresh && current && *current;
    gtk_widget_set_visible(GTK_WIDGET(browser.path_label), visible);
}

void SetContent(GtkWindow* window, GtkWidget* child)
{
    auto& browser = State(window);
    gtk_overlay_set_child(browser.overlay, child);
    UpdatePathOverlay(browser, false);
}

void SetPathVisible(Browser& browser, bool visible)
{
    browser.show_path = visible;
    UpdatePathOverlay(browser, true);
}

void ShowError(GtkWindow* window, const char* message)
{
    auto* label = gtk_label_new(message);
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
        const char* mode = show.random() ? "Random slideshow" : "Slideshow";
        if (browser.monitors)
        {
            mode = show.random() ? "Random slideshow on all monitors" : "Slideshow on all monitors";
        }
        g_autofree char* title = g_strdup_printf("%s (%u ms) — %s", mode, show.interval(), name);
        gtk_window_set_title(window, title);
        return;
    }
    gtk_window_set_title(window, name);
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
            gtk_window_fullscreen_on_monitor(window, monitor);
            continue;
        }
        auto* screen = CreateWindow(G_APPLICATION(gtk_window_get_application(window)), window);
        State(screen).index = browser.screens.size();
        State(screen).show_path = browser.show_path;
        browser.screens.push_back(screen);
        gtk_window_fullscreen_on_monitor(screen, monitor);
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
    auto* widget = GTK_WIDGET(window);
    auto* display = gtk_widget_get_display(widget);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    GdkMonitor* monitor = (display && surface) ? gdk_display_get_monitor_at_surface(display, surface) : nullptr;
    if (monitor)
    {
        GdkRectangle geometry{};
        gdk_monitor_get_geometry(monitor, &geometry);
        const int scale = std::max(1, gdk_monitor_get_scale_factor(monitor));
        if (geometry.width > 0 && geometry.height > 0)
        {
            return {geometry.width * scale, geometry.height * scale};
        }
    }
    if (display)
    {
        auto* monitors = gdk_display_get_monitors(display);
        if (monitors && g_list_model_get_n_items(monitors) > 0)
        {
            g_autoptr(GdkMonitor) first = GDK_MONITOR(g_list_model_get_item(monitors, 0));
            if (first)
            {
                GdkRectangle geometry{};
                gdk_monitor_get_geometry(first, &geometry);
                const int scale = std::max(1, gdk_monitor_get_scale_factor(first));
                if (geometry.width > 0 && geometry.height > 0)
                {
                    return {geometry.width * scale, geometry.height * scale};
                }
            }
        }
    }
    const int scale = std::max(1, gtk_widget_get_scale_factor(widget));
    const int width = gtk_widget_get_width(widget);
    const int height = gtk_widget_get_height(widget);
    if (width > 0 && height > 0)
    {
        return {width * scale, height * scale};
    }
    return {1920, 1080};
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
    auto* picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(texture));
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
}

void Browser::Present(std::shared_ptr<const AppViewState> state)
{
    const auto previous = view;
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
        SetPathVisible(browser, state->show_path && !refresh);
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
        switch (screen.state)
        {
        case ScreenState::Scanning:
            SetContent(target, gtk_label_new(state->recursive ? "Searching subfolders…" : "Finding images…"));
            break;
        case ScreenState::Loading:
            if (!state->slideshow.running() || !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
            {
                SetContent(target, gtk_label_new("Loading…"));
            }
            break;
        case ScreenState::Ready:
        {
            g_autoptr(GError) error = nullptr;
            if (!PresentMappedFrame(target, *screen.frame, &error))
            {
                ShowError(target, error->message);
            }
            break;
        }
        case ScreenState::Error:
            ShowError(target, screen.error.c_str());
            break;
        case ScreenState::Empty:
            break;
        }
        if (refresh)
        {
            RefreshDiagnostics(window);
        }
    }
    if (!state->scan_error.empty() && state->sequential.total)
    {
        gtk_window_set_title(window, state->scan_error.c_str());
    }
}

struct ScanRequest
{
    std::string path;
    bool recursive;
};

void ScanFolder(GTask* task, gpointer, gpointer data, GCancellable* cancel)
{
    try
    {
        auto folder = std::make_unique<Folder>();
        GError* error = nullptr;
        const auto& request = *static_cast<ScanRequest*>(data);
        if (!folder->Scan(request.path.c_str(), cancel, &error, request.recursive))
        {
            g_task_return_error(task, error);
            return;
        }
        g_task_return_pointer(task, folder.release(), [](gpointer value) { delete static_cast<Folder*>(value); });
    }
    catch (const std::exception&)
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not build the image list.");
    }
}

void Browser::Scan(const PlatformPath& path, bool recursive, std::function<void(ScanResult)> complete)
{
    using Completion = std::function<void(ScanResult)>;
    scan = g_cancellable_new();
    g_autoptr(GTask) task = g_task_new(nullptr, scan, [](GObject*, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Completion> callback(static_cast<Completion*>(data));
        g_autoptr(GError) error = nullptr;
        auto* value = g_task_propagate_pointer(G_TASK(result), &error);
        std::shared_ptr<Folder> folder(static_cast<Folder*>(value));
        if (folder)
        {
            (*callback)(ScanResult::Success({folder, &folder->files}));
        }
        else
        {
            const auto code = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? ErrorCode::Cancelled
                                                                                       : ErrorCode::IoFailure;
            (*callback)(ScanResult::Failure({ErrorDomain::FileSystem, code, error->code, error->message}));
        }
    }, new Completion(std::move(complete)));
    g_task_set_task_data(task, new ScanRequest{path.ToNativeString(), recursive},
                         [](gpointer data) { delete static_cast<ScanRequest*>(data); });
    g_task_run_in_thread(task, ScanFolder);
}

void Load(GtkWindow* window, GFile* file)
{
    g_autofree char* path = g_file_get_path(file);
    if (!path)
    {
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Select a local image or folder.");
        gtk_alert_dialog_show(alert, window);
        return;
    }
    State(window).controller->Open(path);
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
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Drop one local image or folder at a time.");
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
    const auto stats = browser.Cache()->Snapshot();
    g_autofree char* size = g_format_size_full(stats.bytes, G_FORMAT_SIZE_IEC_UNITS);
    const double average = stats.decoded ? stats.decode_us / (1000.0 * stats.decoded) : 0;
    const auto& view = *browser.view;
    const bool has_folder = view.sequential.total > 0;
    const bool slideshow_running = view.slideshow.running();
    const auto& cycle = view.slideshow.random() ? view.random : view.sequential;
    const unsigned percent = cycle.total ? static_cast<unsigned>(cycle.position * 100 / cycle.total) : 0;
    const double interval_seconds = view.slideshow.interval() / 1000.0;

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
            SetFormattedLabel(diag.folder_position, "%zu", view.sequential.position);
            SetFormattedLabel(diag.folder_total, "/ %zu", view.sequential.total);
        }

        gtk_widget_set_visible(diag.slideshow_row_label, slideshow_running);
        gtk_widget_set_visible(diag.slideshow_row_box, slideshow_running);
        if (slideshow_running)
        {
            gtk_label_set_text(diag.slideshow_mode, view.slideshow.random() ? "Random" : "Sequential");
            SetFormattedLabel(diag.slideshow_position, "%zu", cycle.position);
            SetFormattedLabel(diag.slideshow_total, "/ %zu", cycle.total);
            SetFormattedLabel(diag.slideshow_percent, "%u%%", percent);
            SetFormattedLabel(diag.slideshow_interval, "%.2f", interval_seconds);
        }

        SetFormattedLabel(diag.cache_frames, "%zu", stats.frames);
        gtk_label_set_text(diag.cache_bytes, size);
        SetFormattedLabel(diag.cache_hits, "%" G_GUINT64_FORMAT, stats.hits);

        SetFormattedLabel(diag.preload_decoded, "%" G_GUINT64_FORMAT, stats.preloaded);
        SetFormattedLabel(diag.preload_active, "%zu", stats.preloading);
        SetFormattedLabel(diag.preload_queued, "%zu", stats.queued);

        SetFormattedLabel(diag.loading_busy, "%zu", stats.busy);
        SetFormattedLabel(diag.loading_decoded, "%" G_GUINT64_FORMAT, stats.decoded);
        SetFormattedLabel(diag.loading_failed, "%" G_GUINT64_FORMAT, stats.failed);
        SetFormattedLabel(diag.loading_avg, "%.1f", average);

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
                const std::size_t accounted = target.frames + target.loading + target.queued;
                const std::size_t total = std::max(accounted, view.sequential.total);
                const unsigned target_percent = total ? static_cast<unsigned>(target.frames * 100 / total) : 0;
                g_autofree char* target_size = g_format_size_full(target.bytes, G_FORMAT_SIZE_IEC_UNITS);
                SetFormattedLabel(row.resolution, "%d \xC3\x97 %d", target.target.width, target.target.height);
                SetFormattedLabel(row.percent, "%u%%", target_percent);
                SetFormattedLabel(row.frames, "%zu", target.frames);
                SetFormattedLabel(row.loading, "%zu", target.loading);
                SetFormattedLabel(row.queued, "%zu", target.queued);
                gtk_label_set_text(row.bytes, target_size);
            }
        }

        std::string item_text;
        if (screen.index < view.screens.size())
        {
            const auto& screen_view = view.screens[screen.index];
            if (screen_view.state == ScreenState::Ready || screen_view.state == ScreenState::Loading ||
                screen_view.state == ScreenState::Error)
            {
                item_text = FormatItemOverlay(screen_view);
            }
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
        if (browser.view->show_path)
        {
            browser.controller->Dispatch(AppCommand::ShowCurrentPath);
        }
        RefreshDiagnostics(primary);
        browser.refresh = g_timeout_add(250, RefreshDiagnostics, primary);
    }
    else
    {
        g_clear_handle_id(&browser.refresh, g_source_remove);
    }
    ForEachScreen(browser, [visible](Browser& screen) {
        if (visible)
        {
            SetPathVisible(screen, false);
        }
        gtk_widget_set_visible(screen.diagnostics.root, visible);
    });
}

void ActiveChanged(GtkWindow* window, GParamSpec*, gpointer)
{
    if (!gtk_window_is_active(window))
    {
        SetDiagnostics(window, false);
    }
}

GdkModifierType DiagnosticModifier(guint key)
{
    if (key == GDK_KEY_Control_L || key == GDK_KEY_Control_R)
    {
        return GDK_CONTROL_MASK;
    }
    if (key == GDK_KEY_Alt_L || key == GDK_KEY_Alt_R)
    {
        return GDK_ALT_MASK;
    }
    return GdkModifierType{};
}

void KeyReleased(GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer data)
{
    if (DiagnosticModifier(key))
    {
        SetDiagnostics(GTK_WINDOW(data), false);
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
    if (browser.drag_fullscreen == DragFullscreen::Starting)
    {
        browser.drag_fullscreen = DragFullscreen::Moving;
    }
}

void MotionEnterOrMove(GtkEventControllerMotion* controller, double, double, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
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

void FullscreenChanged(GObject* object, GParamSpec*, gpointer)
{
    auto* window = GTK_WINDOW(object);
    auto& browser = State(window);
    if (!gtk_window_is_fullscreen(window) || browser.owner || browser.monitors || !browser.view->sequential.total ||
        browser.view->removing)
    {
        return;
    }
    const auto target = TargetSizeForWindow(window);
    const auto previous = browser.view->screens.front().target;
    if (target.width != previous.width || target.height != previous.height)
    {
        browser.controller->Dispatch(AppCommand::Reload);
    }
}

void PrimaryClick(GtkGestureClick* gesture, int n_press, double, double, gpointer data)
{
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
        auto* primary = browser.owner;
        State(primary).controller->Dispatch(AppCommand::StopSlideshow);
        return true;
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
    constexpr int kFirstTargetRow = 5;
    auto dot = []() { return CreateTextLabel("\xC2\xB7", 8, 8); };
    while (diag.target_rows.size() < count)
    {
        const int row_index = kFirstTargetRow + static_cast<int>(diag.target_rows.size());
        DiagnosticsTargetRow row;
        auto* resolution = CreateTextLabel("", 0, 14);
        row.resolution = GTK_LABEL(resolution);
        row.percent = CreateNumberLabel(5);
        auto* ready_unit = CreateTextLabel("ready", 4);
        auto* dot1 = dot();
        row.frames = CreateNumberLabel(5);
        auto* frames_unit = CreateTextLabel("frames", 4);
        auto* dot2 = dot();
        row.loading = CreateNumberLabel(6);
        auto* loading_unit = CreateTextLabel("loading", 4);
        auto* dot3 = dot();
        row.queued = CreateNumberLabel(6);
        auto* queued_unit = CreateTextLabel("queued", 4);
        auto* dot4 = dot();
        row.bytes = CreateNumberLabel(9);

        gtk_grid_attach(diag.grid, resolution, 0, row_index, 1, 1);
        gtk_grid_attach(diag.grid, GTK_WIDGET(row.percent), 1, row_index, 1, 1);
        gtk_grid_attach(diag.grid, ready_unit, 2, row_index, 1, 1);
        gtk_grid_attach(diag.grid, dot1, 3, row_index, 1, 1);
        gtk_grid_attach(diag.grid, GTK_WIDGET(row.frames), 4, row_index, 1, 1);
        gtk_grid_attach(diag.grid, frames_unit, 5, row_index, 1, 1);
        gtk_grid_attach(diag.grid, dot2, 6, row_index, 1, 1);
        gtk_grid_attach(diag.grid, GTK_WIDGET(row.loading), 7, row_index, 1, 1);
        gtk_grid_attach(diag.grid, loading_unit, 8, row_index, 1, 1);
        gtk_grid_attach(diag.grid, dot3, 9, row_index, 1, 1);
        gtk_grid_attach(diag.grid, GTK_WIDGET(row.queued), 10, row_index, 1, 1);
        gtk_grid_attach(diag.grid, queued_unit, 11, row_index, 1, 1);
        gtk_grid_attach(diag.grid, dot4, 12, row_index, 1, 1);
        gtk_grid_attach(diag.grid, GTK_WIDGET(row.bytes), 13, row_index, 1, 1);

        row.widgets = {resolution,
                       GTK_WIDGET(row.percent),
                       ready_unit,
                       dot1,
                       GTK_WIDGET(row.frames),
                       frames_unit,
                       dot2,
                       GTK_WIDGET(row.loading),
                       loading_unit,
                       dot3,
                       GTK_WIDGET(row.queued),
                       queued_unit,
                       dot4,
                       GTK_WIDGET(row.bytes)};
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
    diag.grid = grid;
    gtk_grid_set_row_spacing(grid, 2);
    gtk_grid_set_column_spacing(grid, 0);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(grid));

    auto dot = []() { return CreateTextLabel("\xC2\xB7", 8, 8); };

    // Row 0: Folder
    diag.folder_row_label = CreateTextLabel("Folder", 0, 14);
    diag.folder_position = CreateNumberLabel(5);
    diag.folder_total = GTK_LABEL(CreateTextLabel("/ 0", 4));
    gtk_grid_attach(grid, diag.folder_row_label, 0, 0, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.folder_position), 1, 0, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.folder_total), 2, 0, 12, 1);

    // Row 1: Slideshow (shown only while running)
    diag.slideshow_row_label = CreateTextLabel("Slideshow", 0, 14);
    auto* slide_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    diag.slideshow_row_box = slide_box;
    diag.slideshow_mode = GTK_LABEL(CreateTextLabel("Sequential"));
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
    gtk_grid_attach(grid, CreateTextLabel("Cache", 0, 14), 0, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_frames), 1, 2, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("frames", 4), 2, 2, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_bytes), 4, 2, 2, 1);
    gtk_grid_attach(grid, dot(), 6, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.cache_hits), 7, 2, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("hits", 4), 8, 2, 1, 1);

    // Row 3: Preload
    diag.preload_decoded = CreateNumberLabel(5);
    diag.preload_active = CreateNumberLabel(5);
    diag.preload_queued = CreateNumberLabel(6);
    gtk_grid_attach(grid, CreateTextLabel("Preload", 0, 14), 0, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_decoded), 1, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("decoded", 4), 2, 3, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_active), 4, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("active", 4), 5, 3, 1, 1);
    gtk_grid_attach(grid, dot(), 6, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.preload_queued), 7, 3, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("queued", 4), 8, 3, 1, 1);

    // Row 4: Loading
    diag.loading_busy = CreateNumberLabel(5);
    diag.loading_decoded = CreateNumberLabel(5);
    diag.loading_failed = CreateNumberLabel(6);
    diag.loading_avg = CreateNumberLabel(6);
    gtk_grid_attach(grid, CreateTextLabel("Loading", 0, 14), 0, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_busy), 1, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("busy", 4), 2, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 3, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_decoded), 4, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("decoded", 4), 5, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 6, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_failed), 7, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("failed", 4), 8, 4, 1, 1);
    gtk_grid_attach(grid, dot(), 9, 4, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(diag.loading_avg), 10, 4, 1, 1);
    gtk_grid_attach(grid, CreateTextLabel("ms avg", 4), 11, 4, 1, 1);

    diag.item_label = GTK_LABEL(gtk_label_new(nullptr));
    gtk_label_set_wrap(diag.item_label, true);
    gtk_label_set_wrap_mode(diag.item_label, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(diag.item_label, 0.0f);
    gtk_widget_set_halign(GTK_WIDGET(diag.item_label), GTK_ALIGN_START);
    gtk_widget_set_visible(GTK_WIDGET(diag.item_label), false);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(diag.item_label));
    return diag;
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
