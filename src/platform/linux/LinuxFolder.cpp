#include "LinuxFolder.h"

namespace
{
bool IsImageName(const char* name)
{
    const char* extension = g_strrstr(name, ".");
    return extension && (!g_ascii_strcasecmp(extension, ".jpg") || !g_ascii_strcasecmp(extension, ".jpeg") ||
                         !g_ascii_strcasecmp(extension, ".jpe") || !g_ascii_strcasecmp(extension, ".png") ||
                         !g_ascii_strcasecmp(extension, ".bmp") || !g_ascii_strcasecmp(extension, ".gif") ||
                         !g_ascii_strcasecmp(extension, ".tif") || !g_ascii_strcasecmp(extension, ".tiff") ||
                         !g_ascii_strcasecmp(extension, ".ico") || !g_ascii_strcasecmp(extension, ".heif") || !g_ascii_strcasecmp(extension, ".heic"));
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

void LinuxFolder::Add(const char* path, bool select)
{
    const auto key = SortKey(path);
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

std::vector<std::string> LinuxFolder::PreloadPaths() const
{
    const auto ordered = files.PathsFromCurrent();
    std::vector<std::string> result;
    if (ordered.size() <= 1)
    {
        return result;
    }

    result.reserve(ordered.size() - 1);
    std::size_t forward = 1;
    std::size_t backward = ordered.size() - 1;
    while (forward <= backward)
    {
        result.push_back(paths_.at(ordered[forward++]));
        if (forward <= backward)
        {
            result.push_back(paths_.at(ordered[backward--]));
        }
        if (forward <= backward)
        {
            result.push_back(paths_.at(ordered[forward++]));
        }
    }
    return result;
}

bool LinuxFolder::Forget(const std::string& path)
{
    const auto key = SortKey(path.c_str());
    if (!files.MoveTo(key))
    {
        return false;
    }
    files.RemoveCurrent();
    paths_.erase(key);
    if (!files.Empty() && files.CurrentPath().empty())
    {
        files.MoveToPrevious();
    }
    return true;
}

bool LinuxFolder::Select(const std::string& path)
{
    return files.MoveTo(SortKey(path.c_str()));
}

bool LinuxFolder::Scan(const char* path, GCancellable* cancel, GError** error, bool recursive)
{
    const bool folder = g_file_test(path, G_FILE_TEST_IS_DIR);
    g_autofree char* directory = folder ? g_strdup(path) : g_path_get_dirname(path);
    if (!folder)
    {
        Add(path, true);
    }

    // Keep only one directory open, even when the tree is deeply nested.
    std::vector<std::string> pending{directory};
    while (!pending.empty())
    {
        if (g_cancellable_set_error_if_cancelled(cancel, error))
        {
            return false;
        }
        const auto current = std::move(pending.back());
        pending.pop_back();
        const bool required = folder && current == directory;
        g_autoptr(GDir) entries = g_dir_open(current.c_str(), 0, required ? error : nullptr);
        if (!entries)
        {
            if (required)
            {
                return false;
            }
            // Skip unreadable children and preserve explicitly opened files in unlistable folders.
            continue;
        }

        while (const char* name = g_dir_read_name(entries))
        {
            if (g_cancellable_set_error_if_cancelled(cancel, error))
            {
                return false;
            }
            const bool image = IsImageName(name);
            if (!recursive && !image)
            {
                continue;
            }
            g_autofree char* full = g_build_filename(current.c_str(), name, nullptr);
            if (image && g_file_test(full, G_FILE_TEST_IS_REGULAR))
            {
                Add(full, false);
            }
            else if (recursive && !g_file_test(full, G_FILE_TEST_IS_SYMLINK) && g_file_test(full, G_FILE_TEST_IS_DIR))
            {
                pending.emplace_back(full);
            }
        }
    }
    if (files.Empty())
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            recursive ? "No supported images in this folder or its subfolders."
                                      : "No supported images here. Press F9 to search subfolders.");
        return false;
    }
    return true;
}
