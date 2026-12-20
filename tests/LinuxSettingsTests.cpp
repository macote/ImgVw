#include "LinuxSettings.h"

#include <glib/gstdio.h>

int main()
{
    g_autofree char* root = g_dir_make_tmp("imgvw-settings-XXXXXX", nullptr);
    g_assert_nonnull(root);
    g_setenv("XDG_CONFIG_HOME", root, true);
    LinuxSettings settings;
    g_assert_true(settings.Load(nullptr));
    g_assert_cmpuint(settings.interval, ==, 1750);
    settings.interval = 125;
    g_assert_true(settings.Save(nullptr));
    LinuxSettings loaded;
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 125);

    g_autofree char* directory = g_build_filename(root, "imgvw", nullptr);
    g_autofree char* path = g_build_filename(directory, "settings.ini", nullptr);
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=1\nIntervalMs=-1\nWidth=-5\n", -1, nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 1750);
    const char* legacy = "[Viewer]\nVersion=1\nIntervalMs=2250\nWidth=800\nHeight=500\n";
    g_assert_true(g_file_set_contents(path, legacy, -1, nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 2250);
    g_assert_true(loaded.Save(nullptr));
    g_autoptr(GKeyFile) file = g_key_file_new();
    g_assert_true(g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, nullptr));
    g_assert_false(g_key_file_has_key(file, "Viewer", "Width", nullptr));
    g_assert_false(g_key_file_has_key(file, "Viewer", "Height", nullptr));
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=2\n", -1, nullptr));
    g_assert_false(loaded.Load(nullptr));
    g_remove(path);
    g_rmdir(directory);
    g_rmdir(root);
}
