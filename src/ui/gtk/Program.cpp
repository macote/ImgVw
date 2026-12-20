#include "ImageDecoder.h"

#include <gtk/gtk.h>

namespace
{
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

    g_autoptr(GError) error = nullptr;
    auto* frame = static_cast<ImageFrame*>(g_task_propagate_pointer(G_TASK(result), &error));
    if (!frame)
    {
        auto* label = gtk_label_new(error->message);
        gtk_label_set_wrap(GTK_LABEL(label), true);
        gtk_window_set_child(window, label);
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
}

void Load(GtkWindow* window, GFile* file)
{
    g_autofree char* name = g_file_get_parse_name(file);
    gtk_window_set_title(window, name);
    gtk_window_set_child(window, gtk_label_new("Loading…"));
    g_autoptr(GTask) task = g_task_new(window, nullptr, DisplayImage, nullptr);
    g_task_set_task_data(task, g_object_ref(file), g_object_unref);
    g_task_run_in_thread(task, ReadImage);
}

void Selected(GObject* dialog, GAsyncResult* result, gpointer data)
{
    g_autoptr(GtkWindow) window = GTK_WINDOW(data);
    g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(dialog), result, nullptr);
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

GtkWindow* CreateWindow(GApplication* app)
{
    auto* window = GTK_WINDOW(gtk_application_window_new(GTK_APPLICATION(app)));
    gtk_window_set_default_size(window, 900, 600);
    gtk_window_set_title(window, "ImgVw");
    return window;
}

void Activate(GApplication* app, gpointer)
{
    auto* window = CreateWindow(app);
    auto* button = gtk_button_new_with_label("Open JPEG or PNG…");
    gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    g_signal_connect(button, "clicked", G_CALLBACK(ChooseFile), window);
    gtk_window_set_child(window, button);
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
