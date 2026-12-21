#include "GtkViewerWindow.h"

namespace ImgvwGtk
{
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

gboolean Scroll(GtkEventControllerScroll*, double, double dy, gpointer data)
{
    auto* target = GTK_WINDOW(data);
    auto& image = State(target);
    auto& browser = image.owner ? State(image.owner) : image;
    if (!dy || gtk_widget_get_visible(GTK_WIDGET(image.menu)))
    {
        return false;
    }
    const auto command = browser.view->multi ? AppCommand::AdvanceScreen
                                             : dy > 0 ? AppCommand::Next : AppCommand::Previous;
    return browser.controller->Dispatch(command, image.index);
}

struct Removal
{
    LinuxImageFile file;
    RemovalMode mode;
    std::function<void(Result<void>)> complete;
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
        removal.complete(Result<void>::Failure({ErrorDomain::FileSystem,
                                                error ? ErrorCode::IoFailure : ErrorCode::Cancelled,
                                                error ? error->code : 0, error ? error->message : ""}));
        return;
    }
    removal.complete(Result<void>::Success());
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

void Browser::Remove(std::size_t screen, const std::any& identity, bool permanent,
                     std::function<void(Result<void>)> complete)
{
    auto* target = Screen(screen);
    const auto& file = std::any_cast<const LinuxImageFile&>(identity);
    const auto mode = permanent ? RemovalMode::Permanent : RemovalMode::Trash;
    g_autoptr(GTask) task = g_task_new(window, nullptr, RemovalFinished, nullptr);
    g_task_set_task_data(task, new Removal{file, mode, std::move(complete)},
                         [](gpointer data) { delete static_cast<Removal*>(data); });
    if (mode == RemovalMode::Trash)
    {
        g_task_run_in_thread(task, RemoveFile);
        return;
    }

    g_autofree char* name = g_filename_display_name(file.path().c_str());
    g_autoptr(GtkAlertDialog) alert = gtk_alert_dialog_new("Permanently delete this file?");
    g_autofree char* detail = g_strdup_printf("%s\n\nThis cannot be undone.", name);
    gtk_alert_dialog_set_detail(alert, detail);
    const char* buttons[] = {"Cancel", "Delete Permanently", nullptr};
    gtk_alert_dialog_set_buttons(alert, buttons);
    gtk_alert_dialog_set_cancel_button(alert, 0);
    gtk_alert_dialog_set_default_button(alert, 0);
    gtk_alert_dialog_choose(alert, target, nullptr, ConfirmRemoval, g_object_ref(task));
}

void ChangeProfile(GTask* task, gpointer, gpointer data, GCancellable*)
{
    LinuxColorProfiles profiles;
    g_autofree char* uri = data ? g_file_get_uri(G_FILE(data)) : nullptr;
    const auto command = data ? AppCommand::SelectDefaultCmykProfile : AppCommand::UseBundledCmykProfile;
    const auto result = AppController::ChangeProfile(profiles, command, uri ? uri : "");
    if (result)
    {
        g_task_return_boolean(task, true);
    }
    else
    {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", result.Error().message.c_str());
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
            auto* browser = static_cast<Browser*>(g_object_get_data(G_OBJECT(item->data), "browser"));
            if (browser && browser->controller)
            {
                browser->controller->ProfileChanged();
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
    auto& browser = State(window);
    if (browser.view->removing)
    {
        return true;
    }
    if (key == GDK_KEY_Delete && (!mask || mask == GDK_SHIFT_MASK))
    {
        if (!GTK_IS_PICTURE(gtk_overlay_get_child(State(target).overlay)))
        {
            return true;
        }
        return browser.controller->Dispatch(mask ? AppCommand::DeletePermanently : AppCommand::DeleteToTrash,
                                            State(target).index);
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
    AppCommand command;
    switch (key)
    {
    case GDK_KEY_Left:
        command = AppCommand::Previous;
        break;
    case GDK_KEY_Right:
        command = AppCommand::Next;
        break;
    case GDK_KEY_Home:
        command = AppCommand::First;
        break;
    case GDK_KEY_End:
        command = AppCommand::Last;
        break;
    case GDK_KEY_space:
        return browser.refresh || browser.controller->Dispatch(AppCommand::ShowCurrentPath);
    case GDK_KEY_F3:
        command = AppCommand::ToggleSlideshow;
        break;
    case GDK_KEY_F4:
        command = AppCommand::ToggleRandomSlideshow;
        break;
    case GDK_KEY_F5:
        command = AppCommand::ToggleMultiMonitorSlideshow;
        break;
    case GDK_KEY_F6:
        command = AppCommand::ToggleMultiMonitorRandomSlideshow;
        break;
    case GDK_KEY_F7:
    case GDK_KEY_F8:
        browser.controller->Dispatch(key == GDK_KEY_F7 ? AppCommand::IncreaseSlideshowSpeed
                                                        : AppCommand::DecreaseSlideshowSpeed);
        settings.interval = browser.view->slideshow.interval();
        return true;
    case GDK_KEY_F9:
        command = AppCommand::BrowseSubfolders;
        break;
    default:
        return false;
    }
    auto* monitors = gdk_display_get_monitors(gtk_widget_get_display(GTK_WIDGET(window)));
    return browser.controller->Dispatch(command, 0, g_list_model_get_n_items(monitors));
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
    if (browser.view->removing || gtk_widget_get_visible(GTK_WIDGET(image.menu)))
    {
        return;
    }

    browser.controller->Pause(true);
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

    const bool loaded = browser.view->sequential.total != 0;
    const bool multiple = loaded && browser.view->sequential.total > 1;
    g_autoptr(GMenu) browse = g_menu_new();
    add(browse, "next", "Next", "Right", multiple);
    add(browse, "previous", "Previous", "Left", multiple);
    add(browse, "first", "First", "Home", multiple);
    add(browse, "last", "Last", "End", multiple);
    add(browse, "path", browser.show_path ? "Hide File Path" : "Show File Path", "space", loaded);
    add(browse, "recursive", "Include Subfolders", "F9",
        !browser.view->opened_path.Empty() && !browser.view->recursive);
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(browse));

    const auto& show = browser.view->slideshow;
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

    const bool removable = loaded && browser.view->screens[image.index].removable &&
                           GTK_IS_PICTURE(gtk_overlay_get_child(image.overlay));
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
    if (gtk_window_get_application(window))
    {
        auto& browser = State(primary);
        bool paused = gtk_widget_get_visible(GTK_WIDGET(browser.menu));
        for (auto* screen : browser.screens)
        {
            paused |= gtk_widget_get_visible(GTK_WIDGET(State(screen).menu));
        }
        browser.controller->Pause(paused);
    }
}

void RightClick(GtkGestureClick* gesture, int, double x, double y, gpointer data)
{
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    ShowMenu(GTK_WINDOW(data), static_cast<int>(x), static_cast<int>(y));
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

} // namespace ImgvwGtk
