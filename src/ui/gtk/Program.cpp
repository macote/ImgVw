#include "ImageDecoder.h"
#include "LinuxFolder.h"
#include "SlideShowStateMachine.h"

#include <gtk/gtk.h>

namespace
{
struct Browser
{
    std::unique_ptr<LinuxFolder> folder;
    GCancellable* request{};
    GCancellable* scan{};
    std::string opened_path;
    bool recursive{};
    bool decoding{};
    SlideShowStateMachine slideshow{1750, 125, 10000, 125};
    guint timer{};

    void CancelTimer()
    {
        g_clear_handle_id(&timer, g_source_remove);
    }

    void StopSlideShow()
    {
        CancelTimer();
        slideshow.Stop();
    }

    void CancelScan()
    {
        if (scan)
        {
            g_cancellable_cancel(scan);
            g_clear_object(&scan);
        }
    }

    ~Browser()
    {
        StopSlideShow();
        CancelScan();
        g_clear_object(&request);
    }

    void Restart()
    {
        if (request)
        {
            g_cancellable_cancel(request);
            g_object_unref(request);
        }
        request = g_cancellable_new();
    }
};

Browser& State(GtkWindow* window)
{
    return *static_cast<Browser*>(g_object_get_data(G_OBJECT(window), "browser"));
}

void ShowError(GtkWindow* window, const char* message)
{
    auto* label = gtk_label_new(message);
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_window_set_child(window, label);
}

void LoadCurrent(GtkWindow* window);

void UpdateTitle(GtkWindow* window)
{
    auto& browser = State(window);
    g_autoptr(GFile) file = g_file_new_for_path(browser.folder->CurrentPath().c_str());
    g_autofree char* name = g_file_get_parse_name(file);
    const auto& show = browser.slideshow;
    if (show.running())
    {
        const char* mode = show.random() ? "Random slideshow" : "Slideshow";
        g_autofree char* title = g_strdup_printf("%s (%u ms) — %s", mode, show.interval(), name);
        gtk_window_set_title(window, title);
        return;
    }
    gtk_window_set_title(window, name);
}

gboolean AdvanceSlide(gpointer data)
{
    auto* window = GTK_WINDOW(data);
    auto& browser = State(window);
    browser.timer = 0;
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
    auto& browser = State(window);
    browser.CancelTimer();
    if (browser.slideshow.running() && !browser.decoding && browser.folder->files.Size() > 1)
    {
        browser.timer = g_timeout_add(browser.slideshow.interval(), AdvanceSlide, window);
    }
}

void ToggleSlideShow(GtkWindow* window, SlideShowMode mode)
{
    auto& browser = State(window);
    const bool random = mode == SlideShowMode::Random;
    const bool stop = browser.slideshow.running() && browser.slideshow.random() == random;
    browser.StopSlideShow();
    if (!stop)
    {
        if (random)
        {
            browser.folder->files.BeginRandomCycle();
        }
        browser.slideshow.Start(mode);
        ScheduleSlide(window);
    }
    UpdateTitle(window);
}

void ReleaseFrame(gpointer data)
{
    delete static_cast<ImageFrame*>(data);
}

void ReadImage(GTask* task, gpointer, gpointer data, GCancellable*)
{
    g_autofree char* path = g_file_get_path(G_FILE(data));
    if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR))
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Select a local JPEG or PNG file.");
        return;
    }

    GError* error = nullptr;
    g_autoptr(GMappedFile) mapping = g_mapped_file_new(path, false, &error);
    if (!mapping)
    {
        g_task_return_error(task, error);
        return;
    }

    try
    {
        auto frame = DecodeImage(g_mapped_file_get_contents(mapping), g_mapped_file_get_length(mapping));
        if (frame)
        {
            g_task_return_pointer(task, new ImageFrame(std::move(*frame)), ReleaseFrame);
            return;
        }
    }
    catch (const std::bad_alloc&)
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "Insufficient memory to open the image.");
        return;
    }
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Invalid, unsupported or oversized image.");
}

void DisplayImage(GObject* source, GAsyncResult* result, gpointer)
{
    auto* window = GTK_WINDOW(source);
    if (!gtk_window_get_application(window))
    {
        return;
    }

    auto& browser = State(window);
    browser.decoding = false;
    if (g_task_get_cancellable(G_TASK(result)) != browser.request)
    {
        // Coalesce repeated keys into a single decode of the latest selection.
        if (browser.folder)
        {
            LoadCurrent(window);
        }
        return;
    }

    g_autoptr(GError) error = nullptr;
    UpdateTitle(window);
    auto* frame = static_cast<ImageFrame*>(g_task_propagate_pointer(G_TASK(result), &error));
    if (!frame)
    {
        ShowError(window, error->message);
        ScheduleSlide(window);
        return;
    }

    const auto& pixels = *frame->pixels();
    g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(pixels.data(), pixels.size(), ReleaseFrame, frame);
    const auto format = frame->format() == PixelFormat::Bgr8 ? GDK_MEMORY_B8G8R8 : GDK_MEMORY_R8G8B8A8;
    g_autoptr(GdkTexture) texture =
        gdk_memory_texture_new(frame->width(), frame->height(), format, bytes, frame->stride());
    auto* picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(texture));
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_window_set_child(window, picture);
    ScheduleSlide(window);
}

void LoadCurrent(GtkWindow* window)
{
    auto& browser = State(window);
    browser.CancelTimer();
    browser.Restart();
    // Leave the previous slide visible until its replacement is ready.
    if (!browser.slideshow.running() || !GTK_IS_PICTURE(gtk_window_get_child(window)))
    {
        UpdateTitle(window);
        gtk_window_set_child(window, gtk_label_new("Loading…"));
    }
    if (browser.decoding)
    {
        return;
    }
    g_autoptr(GFile) file = g_file_new_for_path(browser.folder->CurrentPath().c_str());
    browser.decoding = true;
    g_autoptr(GTask) task = g_task_new(window, browser.request, DisplayImage, nullptr);
    g_task_set_task_data(task, g_object_ref(file), g_object_unref);
    g_task_run_in_thread(task, ReadImage);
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
        gtk_window_set_child(window, gtk_label_new(recursive ? "Searching subfolders…" : "Finding images…"));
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
    gtk_file_dialog_set_title(dialog, "Open JPEG or PNG");
    gtk_file_dialog_open(dialog, GTK_WINDOW(window), nullptr, Selected, g_object_ref(window));
}

void ChooseFolder(GtkButton*, gpointer window)
{
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    g_object_set_data(G_OBJECT(dialog), "folder", GINT_TO_POINTER(1));
    gtk_file_dialog_set_title(dialog, "Open Folder");
    gtk_file_dialog_select_folder(dialog, GTK_WINDOW(window), nullptr, Selected, g_object_ref(window));
}

gboolean KeyPressed(GtkEventControllerKey*, guint key, guint, GdkModifierType modifiers, gpointer data)
{
    auto* window = GTK_WINDOW(data);
    const auto mask = modifiers & gtk_accelerator_get_default_mod_mask();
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
    auto& folder = browser.folder;
    if (!folder)
    {
        return false;
    }
    bool moved = false;
    switch (key)
    {
    case GDK_KEY_F3:
    case GDK_KEY_F4:
        ToggleSlideShow(window, key == GDK_KEY_F3 ? SlideShowMode::Sequential : SlideShowMode::Random);
        return true;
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

gboolean CloseWindow(GtkWindow* window, gpointer)
{
    auto& browser = State(window);
    browser.StopSlideShow();
    browser.CancelScan();
    if (browser.request)
    {
        g_cancellable_cancel(browser.request);
    }
    return false;
}

GtkWindow* CreateWindow(GApplication* app)
{
    auto* window = GTK_WINDOW(gtk_application_window_new(GTK_APPLICATION(app)));
    gtk_window_set_default_size(window, 900, 600);
    gtk_window_set_title(window, "ImgVw");
    g_object_set_data_full(G_OBJECT(window), "browser", new Browser,
                           [](gpointer value) { delete static_cast<Browser*>(value); });
    g_signal_connect(window, "close-request", G_CALLBACK(CloseWindow), nullptr);
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(KeyPressed), window);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    return window;
}

void Activate(GApplication* app, gpointer)
{
    auto* window = CreateWindow(app);
    auto* button = gtk_button_new_with_label("Open JPEG or PNG…");
    auto* folder = gtk_button_new_with_label("Open Folder…");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    g_signal_connect(button, "clicked", G_CALLBACK(ChooseFile), window);
    g_signal_connect(folder, "clicked", G_CALLBACK(ChooseFolder), window);
    gtk_box_append(GTK_BOX(box), button);
    gtk_box_append(GTK_BOX(box), folder);
    gtk_window_set_child(window, box);
    gtk_window_present(window);
}

void Open(GApplication* app, GFile** files, int count, const char*, gpointer)
{
    for (int i = 0; i < count; ++i)
    {
        auto* window = CreateWindow(app);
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
    return g_application_run(G_APPLICATION(app), argc, argv);
}
