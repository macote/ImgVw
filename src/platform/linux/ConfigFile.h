#pragma once

#include <cerrno>
#include <glib/gstdio.h>

// The caller owns the returned path. Relative XDG_CONFIG_HOME values are invalid.
inline char* ConfigFilePath(const char* filename)
{
    const auto* config = g_get_user_config_dir();
    if (!g_path_is_absolute(config))
    {
        return g_build_filename(g_get_home_dir(), ".config", "imgvw", filename, nullptr);
    }
    return g_build_filename(config, "imgvw", filename, nullptr);
}

inline bool WriteConfigFile(const char* path, const char* contents, gssize size, GError** error)
{
    g_autofree char* directory = g_path_get_dirname(path);
    if (g_mkdir_with_parents(directory, 0700) != 0)
    {
        const int code = errno;
        g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(code), g_strerror(code));
        return false;
    }
    return g_file_set_contents_full(path, contents, size, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}
