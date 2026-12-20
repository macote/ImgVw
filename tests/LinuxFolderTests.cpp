#include "LinuxFolder.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace
{
struct TempFolder
{
    std::filesystem::path path;

    ~TempFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};
} // namespace

int main()
{
    g_autofree char* root = g_dir_make_tmp("imgvw-XXXXXX", nullptr);
    if (!root)
    {
        return 1;
    }
    TempFolder temp{root};
    const auto& dir = temp.path;
    std::filesystem::create_directory(dir / "nested.jpg");
    std::ofstream(dir / "nested.jpg" / "hidden.jpg");
    std::ofstream(dir / "notes.txt");
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    g_autoptr(GError) error = nullptr;
    LinuxFolder empty;
    if (empty.Scan(root, cancel, &error) || !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    {
        std::cerr << "Expected an empty non-recursive folder.\n";
        return 1;
    }
    g_clear_error(&error);

    for (auto name : {"a.png", "A.png", "B.JPEG", "c.jpg", "\xff.png"})
    {
        std::ofstream(dir / name);
    }
    LinuxFolder folder;
    if (!folder.Scan(root, cancel, &error) || folder.files.Size() != 5 || folder.CurrentPath() != dir / "A.png" ||
        folder.files.MoveToPrevious() || !folder.files.MoveToNext() || folder.CurrentPath() != dir / "a.png" ||
        !folder.files.MoveToLast() || folder.CurrentPath() != dir / "\xff.png" || folder.files.MoveToNext())
    {
        std::cerr << "Unexpected order, filename identity or boundary behavior.\n";
        return 1;
    }

    LinuxFolder selected;
    if (!selected.Scan((dir / "B.JPEG").c_str(), cancel, &error) || selected.CurrentPath() != dir / "B.JPEG" ||
        !selected.files.MoveToPrevious() || selected.CurrentPath() != dir / "a.png" ||
        !selected.files.MoveToFirst() || selected.CurrentPath() != dir / "A.png")
    {
        std::cerr << "Opening a file did not preserve its position among siblings.\n";
        return 1;
    }

    g_cancellable_cancel(cancel);
    LinuxFolder cancelled;
    return cancelled.Scan(root, cancel, &error) || !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
}
