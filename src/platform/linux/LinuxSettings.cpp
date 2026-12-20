#include "LinuxSettings.h"

#include <cerrno>

namespace
{
char* SettingsPath()
{
    const char* config = g_get_user_config_dir();
    if (!g_path_is_absolute(config))
    {
        return g_build_filename(g_get_home_dir(), ".config", "imgvw", "settings.ini", nullptr);
    }
    return g_build_filename(config, "imgvw", "settings.ini", nullptr);
}
} // namespace

bool LinuxSettings::Load(GError** error)
{
    *this = LinuxSettings{};
    g_autofree char* path = SettingsPath();
    g_autoptr(GKeyFile) file = g_key_file_new();
    g_autoptr(GError) failure = nullptr;
    if (!g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, &failure))
    {
        if (g_error_matches(failure, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        {
            return true;
        }
        g_propagate_error(error, g_steal_pointer(&failure));
        return false;
    }
    if (g_key_file_get_integer(file, "Viewer", "Version", nullptr) != 1)
    {
        g_set_error_literal(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "Unknown settings version");
        return false;
    }
    const int speed = g_key_file_get_integer(file, "Viewer", "IntervalMs", nullptr);
    if (speed >= 125 && speed <= 10000 && speed % 125 == 0)
    {
        interval = speed;
    }
    show_path = g_key_file_get_boolean(file, "Viewer", "ShowPath", nullptr);
    const int w = g_key_file_get_integer(file, "Viewer", "Width", nullptr);
    const int h = g_key_file_get_integer(file, "Viewer", "Height", nullptr);
    if (w > 0 && h > 0 && w <= 32768 && h <= 32768)
    {
        width = w;
        height = h;
    }
    return true;
}

bool LinuxSettings::Save(GError** error) const
{
    g_autofree char* path = SettingsPath();
    g_autofree char* directory = g_path_get_dirname(path);
    if (g_mkdir_with_parents(directory, 0700) != 0)
    {
        const int code = errno;
        g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(code), g_strerror(code));
        return false;
    }
    g_autoptr(GKeyFile) file = g_key_file_new();
    g_key_file_set_integer(file, "Viewer", "Version", 1);
    g_key_file_set_integer(file, "Viewer", "IntervalMs", interval);
    g_key_file_set_boolean(file, "Viewer", "ShowPath", show_path);
    g_key_file_set_integer(file, "Viewer", "Width", width);
    g_key_file_set_integer(file, "Viewer", "Height", height);
    g_autofree char* contents = g_key_file_to_data(file, nullptr, nullptr);
    return g_file_set_contents_full(path, contents, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}
