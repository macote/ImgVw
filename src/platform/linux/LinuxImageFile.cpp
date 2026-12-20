#include "LinuxImageFile.h"

bool LinuxImageFile::Capture()
{
    return lstat(path_.c_str(), &entry_) == 0 && (S_ISREG(entry_.st_mode) || S_ISLNK(entry_.st_mode));
}

bool LinuxImageFile::Remove(RemovalMode mode, GError** error) const
{
    struct stat current{};
    if (lstat(path_.c_str(), &current) != 0 || current.st_dev != entry_.st_dev || current.st_ino != entry_.st_ino ||
        current.st_ctim.tv_sec != entry_.st_ctim.tv_sec || current.st_ctim.tv_nsec != entry_.st_ctim.tv_nsec ||
        (!S_ISREG(current.st_mode) && !S_ISLNK(current.st_mode)))
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "The file changed or is no longer available. Reopen it before trying again.");
        return false;
    }

    g_autoptr(GFile) file = g_file_new_for_path(path_.c_str());
    return mode == RemovalMode::Trash ? g_file_trash(file, nullptr, error) : g_file_delete(file, nullptr, error);
}
