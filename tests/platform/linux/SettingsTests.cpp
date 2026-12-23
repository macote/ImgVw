#include "Settings.h"
#include "ConfigFile.h"

#include <glib/gstdio.h>
#include <initializer_list>

int main(int argc, char** argv)
{
    g_autofree char* root = g_dir_make_tmp("imgvw-settings-XXXXXX", nullptr);
    g_assert_nonnull(root);
    const bool relative = argc == 2 && g_str_equal(argv[1], "relative");
    g_setenv("HOME", root, true);
    g_setenv("XDG_CONFIG_HOME", relative ? "relative-config" : root, true);
    g_autofree char* config = relative ? g_build_filename(root, ".config", nullptr) : g_strdup(root);
    g_autofree char* profile = ConfigFilePath("default.icc");
    g_autofree char* expected = g_build_filename(config, "imgvw", "default.icc", nullptr);
    g_assert_cmpstr(profile, ==, expected);
    for (const char* locale : {"fr", "fr_CA.UTF-8", "fr-FR", "FR_BE@euro"})
    {
        g_assert_true(LanguageForLocale(locale) == UiLanguage::French);
    }
    g_assert_true(LanguageForLocale("frp") == UiLanguage::English);
    g_assert_true(LanguageForLocale("C") == UiLanguage::English);
    g_assert_true(ResolveUiLanguage(UiLanguagePreference::English, UiLanguage::French) == UiLanguage::English);
    g_assert_true(ResolveUiLanguage(UiLanguagePreference::System, UiLanguage::French) == UiLanguage::French);
    g_assert_true(ParseLanguage("FR") == UiLanguagePreference::French);
    g_assert_true(ParseLanguage("En") == UiLanguagePreference::English);
    g_assert_true(ParseLanguage("unknown") == UiLanguagePreference::System);
    Settings settings;
    g_assert_true(settings.Load(nullptr));
    g_assert_cmpuint(settings.interval, ==, 1750);
    g_assert_true(settings.language == UiLanguagePreference::System);
    settings.language = UiLanguagePreference::French;
    settings.interval = 125;
    g_assert_true(settings.SaveLanguage(nullptr));
    Settings loaded;
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, SlideShowStateMachine::kDefaultInterval);
    g_assert_true(loaded.language == UiLanguagePreference::French);
    settings.language = UiLanguagePreference::English;
    g_assert_true(settings.SaveInterval(nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 125);
    g_assert_true(loaded.language == UiLanguagePreference::French);

    g_autofree char* directory = g_build_filename(config, "imgvw", nullptr);
    g_autofree char* path = g_build_filename(directory, "settings.ini", nullptr);
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=1\nIntervalMs=-1\nWidth=-5\n", -1, nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 1750);
    const char* legacy = "[Viewer]\nVersion=1\nIntervalMs=2250\nWidth=800\nHeight=500\n";
    g_assert_true(g_file_set_contents(path, legacy, -1, nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, 2250);
    g_assert_true(loaded.language == UiLanguagePreference::System);
    g_assert_true(loaded.SaveInterval(nullptr));
    g_autoptr(GKeyFile) file = g_key_file_new();
    g_assert_true(g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, nullptr));
    g_assert_false(g_key_file_has_key(file, "Viewer", "Width", nullptr));
    g_assert_false(g_key_file_has_key(file, "Viewer", "Height", nullptr));
    const char* extra = "[Viewer]\nVersion=1\nLanguage=fr\nCustom=42\n[Other]\nFlag=true\n";
    g_assert_true(g_file_set_contents(path, extra, -1, nullptr));
    g_assert_true(settings.SaveInterval(nullptr));
    g_assert_true(settings.SaveLanguage(nullptr));
    g_assert_true(g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, nullptr));
    g_assert_cmpint(g_key_file_get_integer(file, "Viewer", "Custom", nullptr), ==, 42);
    g_assert_true(g_key_file_get_boolean(file, "Other", "Flag", nullptr));
    g_assert_true(g_file_set_contents(path, "[Viewer]\nVersion=2\n", -1, nullptr));
    g_assert_false(loaded.Load(nullptr));
    g_assert_false(settings.SaveInterval(nullptr));
    g_assert_false(settings.SaveLanguage(nullptr));
    g_assert_false(loaded.Load(nullptr));
    for (const auto* invalid : {"0", "abc", "126", "10125", "4294967421"})
    {
        g_autofree char* data = g_strdup_printf("[Viewer]\nVersion=1\nIntervalMs=%s\n", invalid);
        g_assert_true(g_file_set_contents(path, data, -1, nullptr));
        g_assert_true(loaded.Load(nullptr));
        g_assert_cmpuint(loaded.interval, ==, SlideShowStateMachine::kDefaultInterval);
    }
    settings.interval = SlideShowStateMachine::kMaximumInterval;
    g_assert_true(settings.SaveInterval(nullptr));
    g_assert_true(settings.SaveLanguage(nullptr));
    g_assert_true(loaded.Load(nullptr));
    g_assert_cmpuint(loaded.interval, ==, SlideShowStateMachine::kMaximumInterval);
    g_assert_true(loaded.language == UiLanguagePreference::English);
    g_remove(path);
    g_rmdir(directory);
    g_assert_true(g_file_set_contents(directory, "blocked", -1, nullptr));
    g_autoptr(GError) failure = nullptr;
    g_assert_false(settings.SaveLanguage(&failure));
    g_assert_nonnull(failure);
    g_assert_false(settings.SaveInterval(nullptr));
    g_remove(directory);
    if (relative)
    {
        g_rmdir(config);
    }
    g_rmdir(root);
}
