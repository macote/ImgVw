#include "Folder.h"

#include "ImageExtensions.h"

#include <utility>

std::string Folder::CurrentPath() const
{
    return files.CurrentPath().ToNativeString();
}

std::vector<std::string> Folder::PreloadPaths() const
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

bool Folder::Forget(const std::string& path)
{
    return files.RemoveAndSelectNeighbor(path);
}

bool Folder::Select(const std::string& path)
{
    return files.MoveTo(path);
}

bool Folder::Scan(const char* path, GCancellable* cancel, GError** error, bool recursive, const Found& found)
{
    if (g_cancellable_set_error_if_cancelled(cancel, error))
    {
        return false;
    }
    const bool folder = g_file_test(path, G_FILE_TEST_IS_DIR);
    g_autofree char* directory = folder ? g_strdup(path) : g_path_get_dirname(path);
    if (!folder)
    {
        // Let an explicit selection start decoding before listing its siblings.
        if (found)
        {
            found(path);
        }
        else
        {
            files.Add(path);
            files.MoveTo(path);
        }
    }
    return Walk({directory}, true, recursive, cancel, error, found);
}

bool Folder::ScanSubfolders(std::vector<PlatformPath> pending, GCancellable* cancel, GError** error, const Found& found)
{
    return Walk(std::move(pending), false, true, cancel, error, found);
}

bool Folder::Walk(std::vector<PlatformPath> pending, bool explicit_root, bool recursive, GCancellable* cancel,
                  GError** error, const Found& found)
{
    while (!pending.empty())
    {
        if (g_cancellable_set_error_if_cancelled(cancel, error))
        {
            return false;
        }
        auto current = std::move(pending.back()).ToNativeString();
        pending.pop_back();
        const bool root = std::exchange(explicit_root, false);
        if (!root && g_file_test(current.c_str(), G_FILE_TEST_IS_SYMLINK))
        {
            continue;
        }
        g_autoptr(GDir) entries = g_dir_open(current.c_str(), 0, root ? error : nullptr);
        if (!entries)
        {
            if (root)
            {
                return false;
            }
            incomplete = true;
            continue;
        }
        while (const char* name = g_dir_read_name(entries))
        {
            if (g_cancellable_set_error_if_cancelled(cancel, error))
            {
                return false;
            }
            g_autofree char* full = g_build_filename(current.c_str(), name, nullptr);
            if (ImageFamilyForName(std::string_view(name)) != ImageFamily::Unsupported &&
                g_file_test(full, G_FILE_TEST_IS_REGULAR))
            {
                if (found)
                {
                    found(full);
                }
                else
                {
                    files.Add(full);
                }
            }
            else if (!g_file_test(full, G_FILE_TEST_IS_SYMLINK) && g_file_test(full, G_FILE_TEST_IS_DIR))
            {
                (recursive ? pending : subfolders).emplace_back(full);
            }
        }
    }
    return true;
}
