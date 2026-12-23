#include "Settings.h"

#include "ConfigFile.h"

#include <cstring>

namespace
{
bool ReadSettings(GKeyFile* file, const char* path, GError** error)
{
    g_autoptr(GError) failure = nullptr;
    if (!g_key_file_load_from_file(file, path, G_KEY_FILE_KEEP_COMMENTS, &failure))
    {
        if (g_error_matches(failure, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        {
            g_key_file_set_integer(file, "Viewer", "Version", 1);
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
    return true;
}
} // namespace

UiLanguage LanguageForLocale(const char* locale)
{
    if (locale && g_ascii_strncasecmp(locale, "fr", 2) == 0 &&
        (!locale[2] || std::strchr("_-.@", locale[2])))
    {
        return UiLanguage::French;
    }
    return UiLanguage::English;
}

UiLanguagePreference ParseLanguage(const char* code)
{
    return ParseLanguageCode(std::string_view(code ? code : ""));
}

bool Settings::Load(GError** error)
{
    *this = Settings{};
    g_autofree char* path = ConfigFilePath("settings.ini");
    g_autoptr(GKeyFile) file = g_key_file_new();
    if (!ReadSettings(file, path, error))
    {
        return false;
    }
    g_autofree char* code = g_key_file_get_string(file, "Viewer", "Language", nullptr);
    language = ParseLanguage(code);
    const int speed = g_key_file_get_integer(file, "Viewer", "IntervalMs", nullptr);
    interval = SlideShowStateMachine::ValidatedInterval(static_cast<unsigned int>(speed));
    return true;
}

// Language changes take effect immediately. The interval is committed separately on normal exit.
bool Settings::SaveLanguage(GError** error) const
{
    return Save(true, error);
}

bool Settings::SaveInterval(GError** error) const
{
    return Save(false, error);
}

bool Settings::Save(bool save_language, GError** error) const
{
    // Merge only the changed preference with the latest file, including settings from newer builds.
    g_autofree char* path = ConfigFilePath("settings.ini");
    g_autoptr(GKeyFile) file = g_key_file_new();
    if (!ReadSettings(file, path, error))
    {
        return false;
    }
    g_key_file_remove_key(file, "Viewer", "Width", nullptr);
    g_key_file_remove_key(file, "Viewer", "Height", nullptr);
    if (save_language)
    {
        g_key_file_set_string(file, "Viewer", "Language", LanguageCode(language));
    }
    else
    {
        g_key_file_set_integer(file, "Viewer", "IntervalMs", SlideShowStateMachine::ValidatedInterval(interval));
    }
    g_autofree char* contents = g_key_file_to_data(file, nullptr, nullptr);
    return WriteConfigFile(path, contents, -1, error);
}
