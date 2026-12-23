#include "ImageFile.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace
{
struct Sandbox
{
    std::filesystem::path root;

    ~Sandbox()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};
} // namespace

int main()
{
    namespace fs = std::filesystem;
    g_autofree char* root = g_dir_make_tmp("imgvw-removal-XXXXXX", nullptr);
    if (!root)
    {
        return 1;
    }
    Sandbox sandbox{root};
    g_setenv("HOME", root, true);
    g_setenv("XDG_DATA_HOME", root, true);
    const auto path = sandbox.root / "sample.png";
    std::ofstream(path) << "original";
    ImageFile image(path);
    g_autoptr(GError) error = nullptr;
    if (!image.Capture() || !image.Remove(RemovalMode::Trash, &error) || fs::exists(path) ||
        !fs::exists(sandbox.root / "Trash/files/sample.png") ||
        !fs::exists(sandbox.root / "Trash/info/sample.png.trashinfo"))
    {
        std::cerr << "Trash failed: " << (error ? error->message : "missing Trash entry") << '\n';
        return 1;
    }

    std::ofstream(path) << "first";
    if (!image.Capture())
    {
        return 1;
    }
    fs::rename(path, sandbox.root / "renamed.png");
    std::ofstream(path) << "replacement";
    if (image.Remove(RemovalMode::Permanent, &error) || !error || !fs::exists(path))
    {
        std::cerr << "Replacement file was not protected.\n";
        return 1;
    }
    g_clear_error(&error);

    if (image.Remove(RemovalMode::Trash, &error) || !error || !fs::exists(path))
    {
        std::cerr << "Trash must recheck the identity too.\n";
        return 1;
    }
    g_clear_error(&error);

    const auto link = sandbox.root / "link.png";
    fs::create_symlink(path, link);
    ImageFile shortcut(link);
    if (!shortcut.Capture() || !shortcut.Remove(RemovalMode::Permanent, &error) || fs::is_symlink(link) ||
        !fs::exists(path))
    {
        std::cerr << "Removing a symlink should leave its target intact.\n";
        return 1;
    }
    fs::create_symlink(path, link);
    if (!shortcut.Capture() || !shortcut.Remove(RemovalMode::Trash, &error) || fs::is_symlink(link) ||
        !fs::is_symlink(sandbox.root / "Trash/files/link.png") || !fs::exists(path))
    {
        std::cerr << "Trash should move only the symlink.\n";
        return 1;
    }
    // Make the sandbox Trash unavailable. A failed trash request must leave the file in place.
    fs::rename(sandbox.root / "Trash", sandbox.root / "saved-trash");
    std::ofstream(sandbox.root / "Trash") << "blocked";
    if (!image.Capture() || image.Remove(RemovalMode::Trash, &error) || !error || !fs::exists(path))
    {
        std::cerr << "Unavailable Trash did not preserve the image.\n";
        return 1;
    }
    g_clear_error(&error);

    if (!image.Capture() || !image.Remove(RemovalMode::Permanent, &error) || fs::exists(path))
    {
        std::cerr << "Permanent deletion failed.\n";
        return 1;
    }
    return 0;
}
