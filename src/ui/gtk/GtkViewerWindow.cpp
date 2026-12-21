#include "GtkViewerWindow.h"

namespace ImgvwGtk
{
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
        g_task_set_task_data(cleanup, new std::shared_ptr<LinuxFrameCache>(std::move(cache)), nullptr);
        g_task_run_in_thread(cleanup, [](GTask* task, gpointer, gpointer data, GCancellable*) {
            delete static_cast<std::shared_ptr<LinuxFrameCache>*>(data);
            g_task_return_boolean(task, true);
        });
        g_object_unref(cleanup);
    }
}

Browser& State(GtkWindow* window)
{
    return *static_cast<Browser*>(g_object_get_data(G_OBJECT(window), "browser"));
}

std::shared_ptr<LinuxFrameCache> Browser::Cache()
{
    if (owner)
    {
        return State(owner).Cache();
    }
    if (!cache)
    {
        cache = std::make_shared<LinuxFrameCache>();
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

void SetContent(GtkWindow* window, GtkWidget* child)
{
    auto& browser = State(window);
    gtk_overlay_set_child(browser.overlay, child);
    if (!GTK_IS_PICTURE(child))
    {
        gtk_widget_set_visible(GTK_WIDGET(browser.path_label), false);
        return;
    }

    // Change the caption only when the corresponding frame replaces the previous slide.
    gtk_label_set_text(browser.path_label, browser.view->screens[browser.index].display_path.c_str());
    gtk_widget_set_visible(GTK_WIDGET(browser.path_label), browser.show_path);
}

void SetPathVisible(Browser& browser, bool visible)
{
    browser.show_path = visible;
    const bool has_picture = GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay));
    gtk_widget_set_visible(GTK_WIDGET(browser.path_label), visible && has_picture);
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
        auto folder = std::make_unique<LinuxFolder>();
        GError* error = nullptr;
        const auto& request = *static_cast<ScanRequest*>(data);
        if (!folder->Scan(request.path.c_str(), cancel, &error, request.recursive))
        {
            g_task_return_error(task, error);
            return;
        }
        g_task_return_pointer(task, folder.release(), [](gpointer value) { delete static_cast<LinuxFolder*>(value); });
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
        std::shared_ptr<LinuxFolder> folder(static_cast<LinuxFolder*>(value));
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

gboolean RefreshDiagnostics(gpointer data)
{
    auto& browser = State(GTK_WINDOW(data));
    const auto stats = browser.Cache()->Snapshot();
    g_autofree char* size = g_format_size_full(stats.bytes, G_FORMAT_SIZE_IEC_UNITS);
    const double average = stats.decoded ? stats.decode_us / (1000.0 * stats.decoded) : 0;
    g_autofree char* text = g_strdup_printf(
        "Cache   %zu frames · %s · %" G_GUINT64_FORMAT " hits\n"
        "Preload   %" G_GUINT64_FORMAT " decoded · %zu active · %zu queued\n"
        "Loading   %zu busy · %" G_GUINT64_FORMAT " decoded · %" G_GUINT64_FORMAT " failed · %.1f ms avg",
        stats.frames, size, stats.hits, stats.preloaded, stats.preloading, stats.queued,
        stats.busy, stats.decoded, stats.failed, average);
    ForEachScreen(browser, [text](Browser& screen) {
        gtk_label_set_text(GTK_LABEL(screen.diagnostics), text);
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
        gtk_widget_set_visible(screen.diagnostics, visible);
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
            " border: 1px solid #5a5a5a; padding: 6px 8px; }";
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
    gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(label, GTK_ALIGN_END);
    gtk_widget_set_margin_start(label, 12);
    gtk_widget_set_margin_end(label, 12);
    gtk_widget_set_margin_bottom(label, 12);
    gtk_widget_add_css_class(label, "imgvw-overlay");
    gtk_widget_set_can_target(label, false);
    gtk_widget_set_visible(label, false);
    gtk_overlay_add_overlay(browser.overlay, label);

    auto* diagnostics = gtk_label_new(nullptr);
    browser.diagnostics = diagnostics;
    gtk_widget_set_halign(diagnostics, GTK_ALIGN_START);
    gtk_widget_set_valign(diagnostics, GTK_ALIGN_START);
    gtk_widget_set_margin_start(diagnostics, 12);
    gtk_widget_set_margin_top(diagnostics, 12);
    gtk_widget_add_css_class(diagnostics, "imgvw-overlay");
    gtk_widget_set_can_target(diagnostics, false);
    gtk_widget_set_visible(diagnostics, false);
    gtk_overlay_add_overlay(browser.overlay, diagnostics);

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
