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
    settings = {125, true, 800, 500};
    g_assert_true(settings.Save(nullptr));
    LinuxSettings loaded;
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 125);
    g_assert_true(loaded.show_path);
    g_assert_cmpint(loaded.width, ==, 800);
    g_assert_cmpint(loaded.height, ==, 500);

    g_autofree char* directory = g_build_filename(root, "imgvw", nullptr);
    g_autofree char* path = g_build_filename(directory, "settings.ini", nullptr);
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=1\nIntervalMs=-1\nWidth=-5\n", -1, nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 1750);
    g_assert_false(loaded.show_path);
    g_assert_cmpint(loaded.width, ==, 900);
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=2\n", -1, nullptr));
    g_assert_false(loaded.Load(nullptr));
    g_remove(path);
    g_rmdir(directory);
    g_rmdir(root);
}
