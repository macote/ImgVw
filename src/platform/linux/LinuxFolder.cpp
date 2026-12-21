#include "LinuxFolder.h"

#include <utility>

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
} // namespace

void LinuxFolder::Add(const char* path, bool select)
{
    const auto file = PlatformPath::FromNative(path);
    files.Add(file);
    if (select)
    {
        files.MoveTo(file);
    }
}

std::string LinuxFolder::CurrentPath() const
{
    return files.CurrentPath().ToNativeString();
}

std::vector<std::string> LinuxFolder::PreloadPaths() const
{
    auto ordered = files.PreloadPaths();
    std::vector<std::string> result;
    result.reserve(ordered.size());
    for (auto& path : ordered)
    {
        result.push_back(std::move(path).ToNativeString());
    }
    return result;
}

bool LinuxFolder::Forget(const std::string& path)
{
    if (!files.MoveTo(path))
    {
        return false;
    }
    files.RemoveCurrent();
    if (!files.Empty() && files.CurrentPath().Empty())
    {
        files.MoveToPrevious();
    }
    return true;
}

bool LinuxFolder::Select(const std::string& path)
{
    return files.MoveTo(path);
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
