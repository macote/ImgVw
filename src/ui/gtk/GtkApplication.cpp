#include "GtkViewerWindow.h"

namespace ImgvwGtk
{
Settings settings;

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
} // namespace ImgvwGtk

int main(int argc, char** argv)
{
    using namespace ImgvwGtk;
    g_autoptr(GtkApplication) app = gtk_application_new("io.github.macote.ImgVw", G_APPLICATION_HANDLES_OPEN);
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
