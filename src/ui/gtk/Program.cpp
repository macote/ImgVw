#include "ImageDecoder.h"
#include "LinuxCmykProfile.h"
#include "LinuxFolder.h"
#include "LinuxFrameCache.h"
#include "LinuxImageFile.h"
#include "LinuxSettings.h"
#include "SlideSequence.h"
#include "SlideShowStateMachine.h"

#include <gtk/gtk.h>

#include <algorithm>
#include <atomic>

namespace
{
LinuxSettings settings;

enum class DragFullscreen
{
    None,
    Starting,
    Moving
};

struct Browser
{
    std::unique_ptr<LinuxFolder> folder;
    std::shared_ptr<LinuxFrameCache> cache;
    std::shared_ptr<std::atomic<bool>> request;
    GCancellable* scan{};
    std::string opened_path;
    ImageSize target_size{};
    bool recursive{};
    bool decoding{};
    bool removing{};
    bool delete_pressed{};
    DragFullscreen drag_fullscreen{DragFullscreen::None};
    std::optional<LinuxImageFile> displayed;
    bool show_path{};
    GtkOverlay* overlay{};
    GtkPopoverMenu* menu{};
    GtkLabel* path_label{};
    GtkWidget* diagnostics{};
    guint refresh{};
    SlideShowStateMachine slideshow{settings.interval};
    guint timer{};
    GtkWindow* owner{};
    std::vector<GtkWindow*> screens;
    SlideSequence sequence;
    GListModel* monitors{};
    gulong monitor_handler{};
    bool was_fullscreen{};

    std::string ImagePath() const
    {
        return owner ? opened_path : folder->CurrentPath();
    }

    std::shared_ptr<LinuxFrameCache> Cache();

    void CancelTimer()
    {
        g_clear_handle_id(&timer, g_source_remove);
    }

    void StopSlideShow(bool keep_fullscreen = false);

    void CancelScan()
    {
        if (scan)
        {
            g_cancellable_cancel(scan);
            g_clear_object(&scan);
        }
    }

    void CancelRequest()
    {
        if (request)
        {
            request->store(true, std::memory_order_release);
        }
    }

    ~Browser()
    {
        g_clear_handle_id(&refresh, g_source_remove);
        CancelRequest();
        StopSlideShow();
        CancelScan();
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

    void Restart()
    {
        CancelRequest();
        request = std::make_shared<std::atomic<bool>>(false);
    }
};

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

void SetDiagnostics(GtkWindow* window, bool visible);

void Browser::StopSlideShow(bool keep_fullscreen)
{
    CancelTimer();
    slideshow.Stop();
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
    if (!keep_fullscreen && !was_fullscreen)
    {
        gtk_window_unfullscreen(screens.front());
    }
    for (std::size_t i = 1; i < screens.size(); ++i)
    {
        gtk_window_destroy(screens[i]);
    }
    screens.clear();
    sequence = {};
}

void SetContent(GtkWindow* window, GtkWidget* child)
{
    auto& browser = State(window);
    gtk_overlay_set_child(browser.overlay, child);
    if (!GTK_IS_PICTURE(child))
    {
        browser.displayed.reset();
        gtk_widget_set_visible(GTK_WIDGET(browser.path_label), false);
        return;
    }

    // Change the caption only when the corresponding frame replaces the previous slide.
    g_autofree char* path = g_filename_display_name(browser.ImagePath().c_str());
    gtk_label_set_text(browser.path_label, path);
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

void LoadCurrent(GtkWindow* window);

void UpdateTitle(GtkWindow* window)
{
    auto& browser = State(window);
    g_autoptr(GFile) file = g_file_new_for_path(browser.ImagePath().c_str());
    g_autofree char* name = g_file_get_parse_name(file);
    const auto& show = browser.slideshow;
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

GtkWindow* CreateWindow(GApplication* app);
void ScheduleSlide(GtkWindow* window);
void SchedulePreload(GtkWindow* window);

void ShowOnScreen(Browser& browser, std::size_t index, bool rotate = false)
{
    auto& files = browser.folder->files;
    const bool selected = rotate ? files.MoveTo(browser.sequence.Path(index))
                                 : browser.sequence.Select(files, index, browser.slideshow.random());
    if (selected)
    {
        auto* target = browser.screens[index];
        if (index != 0)
        {
            State(target).opened_path = browser.folder->CurrentPath();
        }
        LoadCurrent(target);
    }
    browser.sequence.Restore(files);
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
        auto* screen = CreateWindow(G_APPLICATION(gtk_window_get_application(window)));
        State(screen).owner = window;
        State(screen).show_path = browser.show_path;
        browser.screens.push_back(screen);
        gtk_window_fullscreen_on_monitor(screen, monitor);
        gtk_window_present(screen);
    }
    browser.monitor_handler = g_signal_connect(
        browser.monitors, "items-changed",
        G_CALLBACK(+[](GListModel*, guint, guint, guint, gpointer data) {
            auto* primary = GTK_WINDOW(data);
            State(primary).StopSlideShow();
            UpdateTitle(primary);
        }), window);
    browser.sequence.Start(browser.folder->files, browser.screens.size());
    for (std::size_t i = 1; i < browser.screens.size(); ++i)
    {
        ShowOnScreen(browser, i);
    }
    SchedulePreload(window);
}

gboolean AdvanceSlide(gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
    browser.timer = 0;
    if (browser.monitors)
    {
        if (browser.folder->files.Size() <= browser.screens.size())
        {
            browser.sequence.Rotate(browser.folder->files);
            for (std::size_t i = 0; i < browser.screens.size(); ++i)
            {
                ShowOnScreen(browser, i, true);
            }
        }
        else
        {
            ShowOnScreen(browser, browser.sequence.NextTarget());
        }
        ScheduleSlide(window);
        return G_SOURCE_REMOVE;
    }
    auto& files = browser.folder->files;
    const auto action = browser.slideshow.OnTimer();
    if ((action == SlideShowNavigation::Random && files.MoveToRandom()) ||
        (action == SlideShowNavigation::Sequential && (files.MoveToNext() || files.MoveToFirst())))
    {
        LoadCurrent(window);
    }
    return G_SOURCE_REMOVE;
}

void ScheduleSlide(GtkWindow* window)
{
    if (State(window).owner)
    {
        window = State(window).owner;
    }
    auto& browser = State(window);
    browser.CancelTimer();
    if (gtk_widget_get_visible(GTK_WIDGET(browser.menu)))
    {
        return;
    }
    for (auto* screen : browser.screens)
    {
        if (State(screen).decoding || gtk_widget_get_visible(GTK_WIDGET(State(screen).menu)))
        {
            return;
        }
    }
    if (!browser.removing && browser.slideshow.running() && !browser.decoding && browser.folder->files.Size() > 1)
    {
        browser.timer = g_timeout_add(browser.slideshow.interval(), AdvanceSlide, window);
    }
}

void ToggleSlideShow(GtkWindow* window, SlideShowMode mode, bool multi)
{
    auto& browser = State(window);
    const bool random = mode == SlideShowMode::Random;
    const bool stop = browser.slideshow.running() && browser.slideshow.random() == random &&
                      multi == (browser.monitors != nullptr);
    const bool start_multi = multi && !stop;
    if (start_multi && !browser.monitors)
    {
        browser.was_fullscreen = gtk_window_is_fullscreen(window);
    }
    browser.StopSlideShow(start_multi);
    if (!stop)
    {
        if (random)
        {
            browser.folder->files.BeginRandomCycle();
        }
        browser.slideshow.Start(mode);
        if (multi)
        {
            StartScreens(window);
        }
        ScheduleSlide(window);
    }
    UpdateTitle(window);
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

void SchedulePreload(GtkWindow* window)
{
    auto* primary = State(window).owner ? State(window).owner : window;
    auto& browser = State(primary);
    if (!browser.folder)
    {
        return;
    }

    std::vector<ImageSize> targets;
    auto add_target = [&targets](ImageSize size) {
        const bool exists = std::any_of(targets.begin(), targets.end(), [&size](const ImageSize& item) {
            return item.width == size.width && item.height == size.height;
        });
        if (!exists && size.width > 0 && size.height > 0)
        {
            targets.push_back(size);
        }
    };
    if (browser.monitors && !browser.screens.empty())
    {
        for (auto* screen : browser.screens)
        {
            add_target(TargetSizeForWindow(screen));
        }
    }
    else
    {
        add_target(TargetSizeForWindow(primary));
    }

    const auto paths = browser.folder->PreloadPaths();
    std::vector<FrameKey> keys;
    keys.reserve(paths.size() * targets.size());
    for (const auto& path : paths)
    {
        for (const auto& target : targets)
        {
            keys.push_back({path, target});
        }
    }
    browser.Cache()->SetPreloadQueue(std::move(keys));
}

bool PresentMappedFrame(GtkWindow* window, const CachedFrame& frame, GError** error)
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
    auto& browser = State(window);
    const auto format = frame.format == PixelFormat::Bgr8 ? GDK_MEMORY_B8G8R8 : GDK_MEMORY_R8G8B8A8;
    g_autoptr(GdkTexture) texture = gdk_memory_texture_new(frame.width, frame.height, format, bytes, frame.stride);
    auto* picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(texture));
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_SCALE_DOWN);
    browser.displayed = std::any_cast<const LinuxImageFile&>(frame.identity);
    SetContent(window, picture);
    return true;
}

std::shared_ptr<GtkWindow> HoldWindow(GtkWindow* window)
{
    g_object_ref(window);
    return std::shared_ptr<GtkWindow>(window, [](GtkWindow* ptr) {
        g_idle_add_full(
            G_PRIORITY_DEFAULT, [](gpointer) -> gboolean { return G_SOURCE_REMOVE; }, ptr, g_object_unref);
    });
}

struct FrameDelivery
{
    std::shared_ptr<GtkWindow> window;
    std::shared_ptr<std::atomic<bool>> request;
    LinuxFrameCache::LoadResult result;
};

gboolean DeliverFrame(gpointer data)
{
    auto* delivery = static_cast<FrameDelivery*>(data);
    auto* window = delivery->window.get();
    if (!gtk_window_get_application(window) || delivery->request->load(std::memory_order_acquire))
    {
        return G_SOURCE_REMOVE;
    }

    auto& browser = State(window);
    if (delivery->request != browser.request)
    {
        return G_SOURCE_REMOVE;
    }

    browser.decoding = false;
    UpdateTitle(window);
    if (!delivery->result.frame)
    {
        const char* message =
            delivery->result.error.empty() ? "Invalid, unsupported or oversized image." : delivery->result.error.c_str();
        ShowError(window, message);
        ScheduleSlide(window);
        return G_SOURCE_REMOVE;
    }

    g_autoptr(GError) error = nullptr;
    if (!PresentMappedFrame(window, *delivery->result.frame, &error))
    {
        ShowError(window, error ? error->message : "Could not display the image.");
    }
    ScheduleSlide(window);
    return G_SOURCE_REMOVE;
}

void DestroyFrameDelivery(gpointer data)
{
    delete static_cast<FrameDelivery*>(data);
}

void LoadCurrent(GtkWindow* window)
{
    auto& browser = State(window);
    browser.CancelTimer();
    browser.Restart();

    const auto target = TargetSizeForWindow(window);
    browser.target_size = target;
    const auto path = browser.ImagePath();
    auto cache = browser.Cache();
    if (auto cached = cache->Lookup(path, target))
    {
        if (PresentMappedFrame(window, *cached, nullptr))
        {
            browser.decoding = false;
            UpdateTitle(window);
            SchedulePreload(window);
            ScheduleSlide(window);
            return;
        }
    }

    // Leave the previous slide visible until its replacement is ready.
    if ((!browser.owner && !browser.slideshow.running()) || !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
    {
        UpdateTitle(window);
        SetContent(window, gtk_label_new("Loading…"));
    }
    browser.decoding = true;
    auto request = browser.request;
    auto held_window = HoldWindow(window);
    cache->Request(path, target, request, [held_window, request](LinuxFrameCache::LoadResult result) {
        if (request->load(std::memory_order_acquire))
        {
            return;
        }
        auto* delivery = new FrameDelivery{held_window, request, std::move(result)};
        g_main_context_invoke_full(nullptr, G_PRIORITY_DEFAULT, DeliverFrame, delivery, DestroyFrameDelivery);
    });
    SchedulePreload(window);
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

void FolderReady(GObject* source, GAsyncResult* result, gpointer)
{
    auto* window = GTK_WINDOW(source);
    auto& browser = State(window);
    if (!gtk_window_get_application(window) || g_task_get_cancellable(G_TASK(result)) != browser.scan)
    {
        return;
    }
    g_clear_object(&browser.scan);
    g_autoptr(GError) error = nullptr;
    std::unique_ptr<LinuxFolder> next(static_cast<LinuxFolder*>(g_task_propagate_pointer(G_TASK(result), &error)));
    if (!next)
    {
        browser.recursive = false;
        if (!browser.folder)
        {
            ShowError(window, error->message);
        }
        else
        {
            gtk_window_set_title(window, error->message);
        }
        return;
    }

    // Navigation can continue while F9 scans. Preserve the selection at completion.
    const bool retained = browser.folder && next->Select(browser.folder->CurrentPath());
    browser.folder = std::move(next);
    if (browser.slideshow.running() && browser.slideshow.random())
    {
        browser.folder->files.BeginRandomCycle();
    }
    if (retained)
    {
        SchedulePreload(window);
        ScheduleSlide(window);
    }
    else
    {
        LoadCurrent(window);
    }
}

void StartScan(GtkWindow* window, bool recursive)
{
    auto& browser = State(window);
    browser.CancelScan();
    browser.recursive = recursive;
    browser.scan = g_cancellable_new();
    if (!browser.folder)
    {
        SetContent(window, gtk_label_new(recursive ? "Searching subfolders…" : "Finding images…"));
    }
    g_autoptr(GTask) task = g_task_new(window, browser.scan, FolderReady, nullptr);
    g_task_set_task_data(task, new ScanRequest{browser.opened_path, recursive},
                         [](gpointer data) { delete static_cast<ScanRequest*>(data); });
    g_task_run_in_thread(task, ScanFolder);
}

void Load(GtkWindow* window, GFile* file)
{
    auto& browser = State(window);
    browser.StopSlideShow();
    browser.Restart();
    browser.CancelScan();
    if (browser.cache)
    {
        browser.cache->Clear();
    }
    browser.folder.reset();
    browser.opened_path.clear();
    g_autofree char* name = g_file_get_parse_name(file);
    gtk_window_set_title(window, name);
    g_autofree char* path = g_file_get_path(file);
    if (!path)
    {
        ShowError(window, "Select a local image or folder.");
        return;
    }
    browser.opened_path = path;
    StartScan(window, false);
}

gboolean DropFiles(GtkDropTarget*, const GValue* value, double, double, gpointer data)
{
    auto* target = GTK_WINDOW(data);
    auto* window = State(target).owner ? State(target).owner : target;
    auto& browser = State(window);
    if (browser.removing)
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

void Selected(GObject* dialog, GAsyncResult* result, gpointer data)
{
    g_autoptr(GtkWindow) window = GTK_WINDOW(data);
    const bool folder = g_object_get_data(G_OBJECT(dialog), "folder") != nullptr;
    g_autoptr(GFile) file = folder ? gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(dialog), result, nullptr)
                                   : gtk_file_dialog_open_finish(GTK_FILE_DIALOG(dialog), result, nullptr);
    if (file && gtk_window_get_application(window))
    {
        Load(window, file);
    }
}

void ChooseFile(GtkButton*, gpointer window)
{
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open Image");
    gtk_file_dialog_open(dialog, GTK_WINDOW(window), nullptr, Selected, g_object_ref(window));
}

void ChooseFolder(GtkButton*, gpointer window)
{
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    g_object_set_data(G_OBJECT(dialog), "folder", GINT_TO_POINTER(1));
    gtk_file_dialog_set_title(dialog, "Open Folder");
    gtk_file_dialog_select_folder(dialog, GTK_WINDOW(window), nullptr, Selected, g_object_ref(window));
}

bool Navigate(GtkWindow* window, guint key)
{
    auto& browser = State(window);
    auto& folder = browser.folder;
    bool moved = false;
    switch (key)
    {
    case GDK_KEY_Left:
        moved = folder->files.MoveToPrevious();
        break;
    case GDK_KEY_Right:
        moved = folder->files.MoveToNext();
        break;
    case GDK_KEY_Home:
        moved = folder->files.MoveToFirst();
        break;
    case GDK_KEY_End:
        moved = folder->files.MoveToLast();
        break;
    default:
        return false;
    }
    if (moved)
    {
        if (browser.slideshow.running() && browser.slideshow.random())
        {
            folder->files.BeginRandomCycle();
        }
        LoadCurrent(window);
    }
    return true;
}

gboolean Scroll(GtkEventControllerScroll*, double, double dy, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& target = State(window);
    auto* primary = target.owner ? target.owner : window;
    auto& browser = State(primary);
    if (browser.removing || !browser.folder || dy == 0 || gtk_widget_get_visible(GTK_WIDGET(target.menu)))
    {
        return false;
    }
    if (!browser.monitors)
    {
        return Navigate(primary, dy > 0 ? GDK_KEY_Right : GDK_KEY_Left);
    }

    // Both wheel directions advance the monitor under the pointer in the shared playback order.
    const auto& screens = browser.screens;
    const auto match = std::find(screens.begin(), screens.end(), window);
    if (!target.decoding && match != screens.end())
    {
        ShowOnScreen(browser, static_cast<std::size_t>(match - screens.begin()));
        ScheduleSlide(primary);
    }
    return true;
}

struct Removal
{
    LinuxImageFile file;
    RemovalMode mode;
};

void RemoveFile(GTask* task, gpointer, gpointer data, GCancellable*)
{
    const auto& removal = *static_cast<Removal*>(data);
    GError* error = nullptr;
    if (removal.file.Remove(removal.mode, &error))
    {
        g_task_return_boolean(task, true);
    }
    else
    {
        g_task_return_error(task, error);
    }
}

void RemovalFinished(GObject* source, GAsyncResult* result, gpointer)
{
    auto* window = GTK_WINDOW(source);
    auto& browser = State(window);
    browser.removing = false;
    if (!gtk_window_get_application(window))
    {
        return;
    }

    auto* task = G_TASK(result);
    const auto& removal = *static_cast<Removal*>(g_task_get_task_data(task));
    g_autoptr(GError) error = nullptr;
    const bool removed = g_task_propagate_boolean(task, &error);
    if (removal.mode == RemovalMode::Permanent || error)
    {
        // A modal dialog can receive the key release instead of the image window.
        browser.delete_pressed = false;
        for (auto* screen : browser.screens)
        {
            State(screen).delete_pressed = false;
        }
    }
    if (!removed)
    {
        if (error)
        {
            const char* message = removal.mode == RemovalMode::Trash ? "Could not move the file to Trash"
                                                                    : "Could not delete the file";
            g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("%s", message);
            gtk_alert_dialog_set_detail(alert, error->message);
            gtk_alert_dialog_show(alert, window);
        }
        ScheduleSlide(window);
        return;
    }

    browser.StopSlideShow();
    const auto& path = removal.file.path();
    if (browser.opened_path == path)
    {
        // Future F9 scans must start at the directory, not reinsert the removed file.
        g_autofree char* parent = g_path_get_dirname(path.c_str());
        browser.opened_path = parent;
    }
    const bool restart_scan = browser.scan != nullptr;
    browser.CancelScan();
    if (browser.cache)
    {
        browser.cache->Remove(path);
    }
    browser.folder->Forget(path);
    if (browser.folder->files.Empty())
    {
        if (!restart_scan)
        {
            gtk_window_close(window);
            return;
        }
        browser.folder.reset();
    }
    else
    {
        LoadCurrent(window);
    }
    if (restart_scan)
    {
        StartScan(window, browser.recursive);
    }
}

void ConfirmRemoval(GObject* source, GAsyncResult* result, gpointer data)
{
    g_autoptr(GTask) task = G_TASK(data);
    auto* window = GTK_WINDOW(g_task_get_source_object(task));
    const auto choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, nullptr);
    if (choice == 1 && gtk_window_get_application(window))
    {
        g_task_run_in_thread(task, RemoveFile);
    }
    else
    {
        g_task_return_boolean(task, false);
    }
}

void RequestRemoval(GtkWindow* window, GtkWindow* target, RemovalMode mode)
{
    auto& browser = State(window);
    const auto& image = State(target);
    if (!browser.folder || image.decoding || !image.displayed)
    {
        return;
    }

    browser.CancelTimer();
    browser.removing = true;
    g_autoptr(GTask) task = g_task_new(window, nullptr, RemovalFinished, nullptr);
    g_task_set_task_data(task, new Removal{*image.displayed, mode},
                         [](gpointer data) { delete static_cast<Removal*>(data); });
    if (mode == RemovalMode::Trash)
    {
        g_task_run_in_thread(task, RemoveFile);
        return;
    }

    g_autofree char* name = g_filename_display_name(image.displayed->path().c_str());
    g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Permanently delete this file?");
    g_autofree char* detail = g_strdup_printf("%s\n\nThis cannot be undone.", name);
    gtk_alert_dialog_set_detail(alert, detail);
    const char* buttons[] = {"Cancel", "Delete Permanently", nullptr};
    gtk_alert_dialog_set_buttons(alert, buttons);
    gtk_alert_dialog_set_cancel_button(alert, 0);
    gtk_alert_dialog_set_default_button(alert, 0);
    gtk_alert_dialog_choose(alert, target, nullptr, ConfirmRemoval, g_object_ref(task));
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

void ChangeProfile(GTask* task, gpointer, gpointer data, GCancellable*)
{
    GError* error = nullptr;
    const bool success = data ? SaveCmykProfile(G_FILE(data), &error) : ResetCmykProfile(&error);
    if (success)
    {
        g_task_return_boolean(task, true);
    }
    else
    {
        g_task_return_error(task, error);
    }
}

void ProfileChanged(GObject* source, GAsyncResult* result, gpointer data)
{
    auto* app = GTK_APPLICATION(source);
    g_object_set_data(source, "profile-busy", nullptr);
    g_autoptr(GtkWindow) parent = GTK_WINDOW(data);
    g_autoptr(GError) error = nullptr;
    if (!g_task_propagate_boolean(G_TASK(result), &error))
    {
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Could not change the CMYK profile");
        gtk_alert_dialog_set_detail(alert, error->message);
        auto* window = gtk_window_get_application(parent) ? parent : gtk_application_get_active_window(app);
        gtk_alert_dialog_show(alert, window);
    }
    else
    {
        for (auto* item = gtk_application_get_windows(app); item; item = item->next)
        {
            auto& browser = State(GTK_WINDOW(item->data));
            if (!browser.owner && browser.cache)
            {
                browser.cache->Clear();
            }
        }
        for (auto* item = gtk_application_get_windows(app); item; item = item->next)
        {
            auto* window = GTK_WINDOW(item->data);
            auto& browser = State(window);
            if ((browser.folder || browser.owner) && !browser.removing)
            {
                LoadCurrent(window);
            }
        }
    }
    g_application_release(G_APPLICATION(app));
}

void ApplyProfile(GtkWindow* window, GFile* file)
{
    auto* app = gtk_window_get_application(window);
    if (!app || g_object_get_data(G_OBJECT(app), "profile-busy"))
    {
        return;
    }
    g_object_set_data(G_OBJECT(app), "profile-busy", GINT_TO_POINTER(1));
    g_application_hold(G_APPLICATION(app));
    g_autoptr(GTask) task = g_task_new(app, nullptr, ProfileChanged, g_object_ref(window));
    if (file)
    {
        g_task_set_task_data(task, g_object_ref(file), g_object_unref);
    }
    g_task_run_in_thread(task, ChangeProfile);
}

void ProfileSelected(GObject* source, GAsyncResult* result, gpointer data)
{
    g_autoptr(GtkWindow) window = GTK_WINDOW(data);
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, nullptr);
    if (file)
    {
        ApplyProfile(window, file);
    }
}

void ChooseProfile(GtkWindow* window)
{
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose Default CMYK Profile");
    g_autoptr(GtkFileFilter) filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "ICC profiles");
    gtk_file_filter_add_suffix(filter, "icc");
    gtk_file_filter_add_suffix(filter, "icm");
    g_autoptr(GListStore) filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_open(dialog, window, nullptr, ProfileSelected, g_object_ref(window));
}

bool DispatchShortcut(GtkWindow* target, guint key, GdkModifierType mask)
{
    auto* window = State(target).owner ? State(target).owner : target;
    if (State(window).removing)
    {
        return true;
    }
    if (key == GDK_KEY_Delete && (!mask || mask == GDK_SHIFT_MASK))
    {
        RequestRemoval(window, target, mask ? RemovalMode::Permanent : RemovalMode::Trash);
        return true;
    }
    if (gdk_keyval_to_lower(key) == GDK_KEY_o &&
        (mask == GDK_CONTROL_MASK || mask == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)))
    {
        if (mask & GDK_SHIFT_MASK)
        {
            ChooseFolder(nullptr, window);
        }
        else
        {
            ChooseFile(nullptr, window);
        }
        return true;
    }
    if (mask)
    {
        return false;
    }
    if (key == GDK_KEY_F11)
    {
        ChooseProfile(target);
        return true;
    }
    if (key == GDK_KEY_F12)
    {
        ApplyProfile(target, nullptr);
        return true;
    }
    if (key == GDK_KEY_Escape)
    {
        gtk_window_close(window);
        return true;
    }
    auto& browser = State(window);
    if (key == GDK_KEY_F7 || key == GDK_KEY_F8)
    {
        auto& show = browser.slideshow;
        const bool changed = key == GDK_KEY_F7 ? show.IncreaseSpeed() : show.DecreaseSpeed();
        if (changed)
        {
            settings.interval = show.interval();
        }
        if (changed && show.running())
        {
            ScheduleSlide(window);
            UpdateTitle(window);
        }
        return true;
    }
    if (key == GDK_KEY_F9 && !browser.opened_path.empty())
    {
        if (!browser.recursive)
        {
            StartScan(window, true);
        }
        return true;
    }
    if (!browser.folder)
    {
        return false;
    }
    switch (key)
    {
    case GDK_KEY_space:
        ForEachScreen(browser, [visible = !browser.refresh && !browser.show_path](Browser& screen) {
            SetPathVisible(screen, visible);
        });
        return true;
    case GDK_KEY_F3:
    case GDK_KEY_F4:
    case GDK_KEY_F5:
    case GDK_KEY_F6:
        ToggleSlideShow(window, key == GDK_KEY_F4 || key == GDK_KEY_F6 ? SlideShowMode::Random
                                                                        : SlideShowMode::Sequential,
                        key == GDK_KEY_F5 || key == GDK_KEY_F6);
        return true;
    default:
        return Navigate(window, key);
    }
}

void MenuActivated(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* target = GTK_WINDOW(data);
    const auto* shortcut = static_cast<const char*>(g_object_get_data(G_OBJECT(action), "shortcut"));
    guint key{};
    GdkModifierType mask{};
    if (gtk_accelerator_parse(shortcut, &key, &mask))
    {
        DispatchShortcut(target, key, mask);
    }
}

void ShowMenu(GtkWindow* target, int x, int y)
{
    auto& image = State(target);
    auto& browser = image.owner ? State(image.owner) : image;
    if (browser.removing || gtk_widget_get_visible(GTK_WIDGET(image.menu)))
    {
        return;
    }

    browser.CancelTimer();
    g_autoptr(GMenu) menu = g_menu_new();
    g_autoptr(GSimpleActionGroup) actions = g_simple_action_group_new();
    auto add = [&](GMenu* group, const char* name, const char* label, const char* shortcut, bool enabled = true) {
        g_autoptr(GSimpleAction) action = g_simple_action_new(name, nullptr);
        g_simple_action_set_enabled(action, enabled);
        g_object_set_data_full(G_OBJECT(action), "shortcut", g_strdup(shortcut), g_free);
        g_signal_connect_object(action, "activate", G_CALLBACK(MenuActivated), target, G_CONNECT_DEFAULT);
        g_action_map_add_action(G_ACTION_MAP(actions), G_ACTION(action));

        g_autofree char* detailed = g_strconcat("viewer.", name, nullptr);
        g_autoptr(GMenuItem) item = g_menu_item_new(label, detailed);
        g_menu_item_set_attribute(item, "accel", "s", shortcut);
        g_menu_append_item(group, item);
    };

    g_autoptr(GMenu) open = g_menu_new();
    add(open, "open", "Open Image…", "<Control>o");
    add(open, "folder", "Open Folder…", "<Control><Shift>o");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(open));

    const bool loaded = browser.folder != nullptr;
    const bool multiple = loaded && browser.folder->files.Size() > 1;
    g_autoptr(GMenu) browse = g_menu_new();
    add(browse, "next", "Next", "Right", multiple);
    add(browse, "previous", "Previous", "Left", multiple);
    add(browse, "first", "First", "Home", multiple);
    add(browse, "last", "Last", "End", multiple);
    add(browse, "path", browser.show_path ? "Hide File Path" : "Show File Path", "space", loaded);
    add(browse, "recursive", "Include Subfolders", "F9", !browser.opened_path.empty() && !browser.recursive);
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(browse));

    const auto& show = browser.slideshow;
    const bool single = show.running() && !browser.monitors;
    g_autoptr(GMenu) slides = g_menu_new();
    add(slides, "sequential", single && !show.random() ? "Stop Slideshow" : "Start Slideshow", "F3", loaded);
    add(slides, "random", single && show.random() ? "Stop Random Slideshow" : "Random Slideshow", "F4", loaded);
    auto* display = gtk_widget_get_display(GTK_WIDGET(target));
    if (g_list_model_get_n_items(gdk_display_get_monitors(display)) > 1)
    {
        add(slides, "multi", browser.monitors && !show.random() ? "Stop on All Monitors" : "All Monitors", "F5",
            loaded);
        add(slides, "multi-random", browser.monitors && show.random() ? "Stop Random on All Monitors"
                                                                      : "Random on All Monitors",
            "F6", loaded);
    }
    add(slides, "faster", "Faster", "F7");
    add(slides, "slower", "Slower", "F8");
    g_menu_append_submenu(menu, "Slideshow", G_MENU_MODEL(slides));

    g_autoptr(GMenu) color = g_menu_new();
    add(color, "choose-cmyk", "Choose Default CMYK Profile…", "F11");
    add(color, "reset-cmyk", "Use Built-in CMYK Profile", "F12");
    g_menu_append_submenu(menu, "Color Management", G_MENU_MODEL(color));

    const bool removable = loaded && image.displayed && !image.decoding;
    g_autoptr(GMenu) files = g_menu_new();
    add(files, "trash", "Move to Trash", "Delete", removable);
    add(files, "delete", "Delete Permanently…", "<Shift>Delete", removable);
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(files));
    add(menu, "close", "Close Window", "Escape");

    gtk_widget_insert_action_group(GTK_WIDGET(image.menu), "viewer", G_ACTION_GROUP(actions));
    gtk_popover_menu_set_menu_model(image.menu, G_MENU_MODEL(menu));
    const GdkRectangle point{x, y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(image.menu), &point);
    gtk_popover_popup(GTK_POPOVER(image.menu));
}

void MenuClosed(GtkPopover*, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto* primary = State(window).owner ? State(window).owner : window;
    if (gtk_window_get_application(window) && State(primary).slideshow.running())
    {
        ScheduleSlide(primary);
    }
}

void RightClick(GtkGestureClick* gesture, int, double x, double y, gpointer data)
{
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    ShowMenu(GTK_WINDOW(data), static_cast<int>(x), static_cast<int>(y));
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
    if (browser.drag_fullscreen != DragFullscreen::None || browser.owner || browser.monitors || browser.removing ||
        !gtk_window_is_fullscreen(window) || gtk_widget_get_visible(GTK_WIDGET(browser.menu)) ||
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
    if (!gtk_window_is_fullscreen(window) || browser.owner || browser.monitors || !browser.folder || browser.removing)
    {
        return;
    }
    const auto target = TargetSizeForWindow(window);
    if (target.width != browser.target_size.width || target.height != browser.target_size.height)
    {
        LoadCurrent(window);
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
    if (browser.owner || browser.monitors || browser.removing || gtk_widget_get_visible(GTK_WIDGET(browser.menu)) ||
        !GTK_IS_PICTURE(gtk_overlay_get_child(browser.overlay)))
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

gboolean KeyPressed(GtkEventControllerKey*, guint key, guint, GdkModifierType modifiers, gpointer data)
{
    auto* target = GTK_WINDOW(data);
    auto& image = State(target);
    if (gtk_widget_get_visible(GTK_WIDGET(image.menu)))
    {
        return false;
    }
    // Key events can report the modifier state from before the press.
    if (const auto pressed = DiagnosticModifier(key))
    {
        const auto held = modifiers | pressed;
        SetDiagnostics(target, (held & GDK_CONTROL_MASK) && (held & GDK_ALT_MASK));
        return false;
    }
    const auto mask = static_cast<GdkModifierType>(modifiers & gtk_accelerator_get_default_mod_mask());
    if ((!mask && key == GDK_KEY_Menu) || (mask == GDK_SHIFT_MASK && key == GDK_KEY_F10))
    {
        auto* content = GTK_WIDGET(image.overlay);
        ShowMenu(target, gtk_widget_get_width(content) / 2, gtk_widget_get_height(content) / 2);
        return true;
    }
    if (key == GDK_KEY_Delete && (!mask || mask == GDK_SHIFT_MASK))
    {
        if (image.delete_pressed)
        {
            return true;
        }
        image.delete_pressed = true;
    }
    return DispatchShortcut(target, key, mask);
}

gboolean CloseWindow(GtkWindow* window, gpointer)
{
    auto& browser = State(window);
    if (browser.owner)
    {
        auto* primary = browser.owner;
        State(primary).StopSlideShow();
        UpdateTitle(primary);
        return true;
    }
    browser.drag_fullscreen = DragFullscreen::None;
    browser.StopSlideShow();
    browser.CancelScan();
    browser.CancelRequest();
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

GtkWindow* CreateWindow(GApplication* app)
{
    auto* window = GTK_WINDOW(gtk_application_window_new(GTK_APPLICATION(app)));
    EnsureViewerStyle(gtk_widget_get_display(GTK_WIDGET(window)));
    gtk_window_set_default_size(window, 900, 600);
    gtk_window_set_title(window, "ImgVw");
    g_object_set_data_full(G_OBJECT(window), "browser", new Browser,
                           [](gpointer value) { delete static_cast<Browser*>(value); });
    auto& browser = State(window);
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

void Activate(GApplication* app, gpointer)
{
    auto* window = CreateWindow(app);
    auto* button = gtk_button_new_with_label("Open Image…");
    auto* folder = gtk_button_new_with_label("Open Folder…");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    g_signal_connect(button, "clicked", G_CALLBACK(ChooseFile), window);
    g_signal_connect(folder, "clicked", G_CALLBACK(ChooseFolder), window);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Drop an image or folder here"));
    gtk_box_append(GTK_BOX(box), button);
    gtk_box_append(GTK_BOX(box), folder);
    SetContent(window, box);
    gtk_window_present(window);
}

void Open(GApplication* app, GFile** files, int count, const char*, gpointer)
{
    for (int i = 0; i < count; ++i)
    {
        auto* window = CreateWindow(app);
        gtk_window_fullscreen(window);
        Load(window, files[i]);
        gtk_window_present(window);
    }
}
} // namespace

int main(int argc, char** argv)
{
    g_autoptr(GtkApplication) app = gtk_application_new("com.macote.ImgVw", G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(app, "activate", G_CALLBACK(Activate), nullptr);
    g_signal_connect(app, "open", G_CALLBACK(Open), nullptr);
    g_autoptr(GError) error = nullptr;
    const bool writable = settings.Load(&error);
    if (!writable)
    {
        g_printerr("Cannot load ImgVw settings: %s\n", error->message);
    }
    const auto initial_interval = settings.interval;
    const int result = g_application_run(G_APPLICATION(app), argc, argv);
    if (writable && settings.interval != initial_interval && !settings.Save(&error))
    {
        g_printerr("Cannot save ImgVw settings: %s\n", error->message);
    }
    return result;
}
