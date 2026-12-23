#include "GtkViewerWindow.h"

namespace ImgvwGtk
{
Settings settings;
static bool settings_writable = false;

UiLanguage CurrentLanguage()
{
    static const auto system = LanguageForLocale(g_get_language_names()[0]);
    return ResolveUiLanguage(settings.language, system);
}

const char* Text(Messages::Message message)
{
    return CurrentLanguage() == UiLanguage::French ? message.french : message.english;
}

// Platform and decoder errors arrive as UTF-8 details. Preserve native messages we do not own.
const char* ErrorText(const char* detail)
{
    for (const auto& entry : Messages::Errors)
    {
        if (g_str_equal(detail, entry.english))
        {
            return Text(entry);
        }
    }
    return detail;
}

void ChangeLanguage(GtkWindow* parent, UiLanguagePreference preference)
{
    if (settings.language == preference)
    {
        return;
    }
    settings.language = preference;
    auto* app = gtk_window_get_application(parent);
    for (auto* item = gtk_application_get_windows(app); item; item = item->next)
    {
        if (g_object_get_data(G_OBJECT(item->data), "browser"))
        {
            RefreshLanguage(GTK_WINDOW(item->data));
        }
    }
    if (!settings_writable || !settings.SaveLanguage(nullptr))
    {
        g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("%s", Text(Messages::LanguageSaveFailed));
        gtk_alert_dialog_show(alert, parent);
    }
}

void ShowWelcome(GtkWindow* window, const char* message)
{
    const auto& view = *State(window).view;
    auto* panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_halign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(panel, 16);
    gtk_widget_set_margin_bottom(panel, 16);
    gtk_widget_set_margin_start(panel, 16);
    gtk_widget_set_margin_end(panel, 16);

    auto* logo = gtk_picture_new_for_resource(kLogoResource);
    gtk_picture_set_content_fit(GTK_PICTURE(logo), GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_picture_set_alternative_text(GTK_PICTURE(logo), "ImgVw");
    gtk_box_append(GTK_BOX(panel), logo);
    auto* label = gtk_label_new(message);
    gtk_label_set_wrap(GTK_LABEL(label), true);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
    gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
    gtk_box_append(GTK_BOX(panel), label);

    auto* actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_halign(actions, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(panel), actions);
    const auto add = [&](const char* text, GCallback callback) {
        auto* button = gtk_button_new_with_mnemonic(text);
        g_signal_connect(button, "clicked", callback, window);
        gtk_box_append(GTK_BOX(actions), button);
        return button;
    };
    GtkWidget* focus = nullptr;
    if (!view.scanning)
    {
        focus = add(Text(Messages::BtnOpenImage), G_CALLBACK(ChooseFile));
        add(Text(Messages::BtnOpenFolder), G_CALLBACK(ChooseFolder));
        if (view.can_search_subfolders)
        {
            focus = add(Text(Messages::BtnSearchSubfolders), G_CALLBACK(+[](GtkButton*, gpointer data) {
                State(GTK_WINDOW(data)).controller->Dispatch(AppCommand::BrowseSubfolders);
            }));
        }
    }
    auto* exit_button = add(Text(Messages::BtnExit), G_CALLBACK(+[](GtkButton*, gpointer data) {
        gtk_window_close(GTK_WINDOW(data));
    }));
    SetContent(window, panel);
    gtk_window_set_focus(window, focus ? focus : exit_button);
}

void Activate(GApplication* app, gpointer)
{
    auto* window = CreateWindow(app);
    ShowWelcome(window, Text(Messages::Welcome));
    gtk_window_present(window);
}

void Open(GApplication* app, GFile** files, int count, const char*, gpointer)
{
    for (int i = 0; i < count; ++i)
    {
        auto* window = CreateWindow(app);
        gtk_window_fullscreen(window);
        gtk_window_present(window);
        Load(window, files[i]);
    }
}
} // namespace ImgvwGtk

int main(int argc, char** argv)
{
    using namespace ImgvwGtk;
    constexpr auto kApplicationId = "io.github.macote.ImgVw";
    g_set_prgname(kApplicationId);
    g_set_application_name("ImgVw");
    gtk_window_set_default_icon_name(kApplicationId);
    g_autoptr(GtkApplication) app = gtk_application_new(kApplicationId, G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(app, "activate", G_CALLBACK(Activate), nullptr);
    g_signal_connect(app, "open", G_CALLBACK(Open), nullptr);
    g_autoptr(GError) error = nullptr;
    settings_writable = settings.Load(&error);
    if (!settings_writable)
    {
        g_printerr("Cannot load ImgVw settings: %s\n", error->message);
    }
    const auto initial_interval = settings.interval;
    const int result = g_application_run(G_APPLICATION(app), argc, argv);
    if (settings_writable && settings.interval != initial_interval && !settings.SaveInterval(&error))
    {
        g_printerr("Cannot save ImgVw settings: %s\n", error->message);
    }
    return result;
}
