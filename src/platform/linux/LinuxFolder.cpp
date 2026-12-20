#include "LinuxFolder.h"

namespace
{
bool IsImageName(const char* name)
{
    const char* extension = g_strrstr(name, ".");
    return extension && (!g_ascii_strcasecmp(extension, ".jpg") || !g_ascii_strcasecmp(extension, ".jpeg") ||
                         !g_ascii_strcasecmp(extension, ".jpe") || !g_ascii_strcasecmp(extension, ".png"));
}

// ImgFileList orders wide names and treats backslashes as separators. Reserve non-Unicode keys for
// literal backslashes and invalid UTF-8 bytes, keeping the actual Linux path untouched for I/O.
std::wstring SortKey(const char* name)
{
    std::wstring key;
    while (*name)
    {
        const auto character = g_utf8_get_char_validated(name, -1);
        if (character > 0x10ffff || *name == '\\')
        {
            key.push_back(0x110000 + static_cast<unsigned char>(*name++));
        }
        else
        {
            key.push_back(character);
            name = g_utf8_next_char(name);
        }
    }
    return key;
}
} // namespace

void LinuxFolder::Add(const char* name, const char* path, bool select)
{
    const auto key = SortKey(name);
    paths_.emplace(key, path);
    files.Add(key);
    if (select)
    {
        files.MoveTo(key);
    }
}

const std::string& LinuxFolder::CurrentPath() const
{
    return paths_.at(files.CurrentPath());
}

bool LinuxFolder::Scan(const char* path, GCancellable* cancel, GError** error)
{
    const bool folder = g_file_test(path, G_FILE_TEST_IS_DIR);
    g_autofree char* directory = folder ? g_strdup(path) : g_path_get_dirname(path);
    if (!folder)
    {
        g_autofree char* name = g_path_get_basename(path);
        Add(name, path, true);
    }

    // A file may be readable even when its parent directory cannot be listed.
    g_autoptr(GDir) entries = g_dir_open(directory, 0, folder ? error : nullptr);
    if (!entries)
    {
        return !folder;
    }

    while (const char* name = g_dir_read_name(entries))
    {
        if (g_cancellable_set_error_if_cancelled(cancel, error))
        {
            return false;
        }
        if (IsImageName(name))
        {
            g_autofree char* full = g_build_filename(directory, name, nullptr);
            if (g_file_test(full, G_FILE_TEST_IS_REGULAR))
            {
                Add(name, full, false);
            }
        }
    }
    if (files.Empty())
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "No JPEG or PNG images in this folder.");
        return false;
    }
    return true;
}
