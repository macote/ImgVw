#include "Folder.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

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
    Folder empty;
    if (!empty.Scan(root, cancel, &error) || !empty.files.Empty() || empty.subfolders.empty() || error)
    {
        std::cerr << "Expected an empty non-recursive folder.\n";
        return 1;
    }
    Folder leaf;
    std::filesystem::create_directory(dir / "leaf");
    std::filesystem::create_directory_symlink(dir, dir / "leaf" / "loop");
    if (!leaf.Scan((dir / "leaf").c_str(), cancel, &error) || !leaf.files.Empty() || !leaf.subfolders.empty() || error)
    {
        std::cerr << "A directory symlink should not offer a recursive search.\n";
        return 1;
    }

    std::filesystem::create_directories(dir / "nested.jpg" / "deep");
    std::ofstream(dir / "nested.jpg" / "deep" / "hidden.jpg");
    std::filesystem::create_directory_symlink(dir, dir / "nested.jpg" / "loop");
    Folder nested;
    if (!nested.Scan(root, cancel, &error, true) || nested.files.Size() != 2 ||
        nested.CurrentPath() != dir / "nested.jpg" / "hidden.jpg" || !nested.files.MoveToNext() ||
        nested.CurrentPath() != dir / "nested.jpg" / "deep" / "hidden.jpg")
    {
        std::cerr << "Recursive scan lost duplicate basenames or followed a directory symlink.\n";
        return 1;
    }

    for (auto name : {"a.png", "A.png", "B.JPEG", "c.jpg", "\xff.png"})
    {
        std::ofstream(dir / name);
    }
    Folder folder;
    if (!folder.Scan(root, cancel, &error) || folder.files.Size() != 5 || folder.CurrentPath() != dir / "A.png" ||
        folder.files.MoveToPrevious() || !folder.files.MoveToNext() || folder.CurrentPath() != dir / "a.png" ||
        !folder.files.MoveToLast() || folder.CurrentPath() != dir / "\xff.png" || folder.files.MoveToNext())
    {
        std::cerr << "Unexpected order, filename identity or boundary behavior.\n";
        return 1;
    }

    Folder selected;
    if (!selected.Scan((dir / "B.JPEG").c_str(), cancel, &error) || selected.CurrentPath() != dir / "B.JPEG" ||
        !selected.files.MoveToPrevious() || selected.CurrentPath() != dir / "a.png" ||
        !selected.files.MoveToFirst() || selected.CurrentPath() != dir / "A.png")
    {
        std::cerr << "Opening a file did not preserve its position among siblings.\n";
        return 1;
    }

    // Order in dir is: A.png, a.png, B.JPEG, c.jpg, \xff.png. Selecting B.JPEG should preload c.jpg, a.png, \xff.png, A.png.
    if (!selected.Select((dir / "B.JPEG").string()))
    {
        return 1;
    }
    const auto preload = selected.PreloadPaths();
    if (preload.size() != 4 || preload[0] != dir / "c.jpg" || preload[1] != dir / "a.png" ||
        preload[2] != dir / "\xff.png" || preload[3] != dir / "A.png")
    {
        std::cerr << "PreloadPaths did not prioritize neighbors outward from current selection.\n";
        return 1;
    }
    if (!selected.Select((dir / "A.png").string()))
    {
        return 1;
    }

    Folder recursive;
    if (!recursive.Scan((dir / "B.JPEG").c_str(), cancel, &error, true) || recursive.files.Size() != 7 ||
        recursive.CurrentPath() != dir / "B.JPEG" || !recursive.Select(folder.CurrentPath()) ||
        recursive.CurrentPath() != folder.CurrentPath() || !recursive.files.MoveToNext() ||
        recursive.CurrentPath() != dir / "nested.jpg" / "hidden.jpg")
    {
        std::cerr << "Recursive browsing did not retain the current file or folder ordering.\n";
        return 1;
    }

    if (!nested.Forget((dir / "nested.jpg" / "deep" / "hidden.jpg").string()) ||
        nested.CurrentPath() != dir / "nested.jpg" / "hidden.jpg" || !nested.Forget(nested.CurrentPath()) ||
        !nested.files.Empty() || !selected.Forget(selected.CurrentPath()) || selected.CurrentPath() != dir / "a.png")
    {
        std::cerr << "Removing an image did not select the next or previous entry.\n";
        return 1;
    }

    std::ofstream(dir / "photo.HEIC");
    std::ofstream(dir / "image.HeIf");
    Folder heif;
    if (!heif.Scan(root, cancel, &error) || !heif.Select((dir / "photo.HEIC").string()) ||
        !heif.Select((dir / "image.HeIf").string()))
    {
        std::cerr << "HEIC and HEIF extensions should be case insensitive.\n";
        return 1;
    }

    for (auto name : {"test.HiF", "test.JpE", "test.BmP", "test.GIF", "test.Tif", "test.TIFF", "test.ico"})
    {
        std::ofstream(dir / name);
        Folder images;
        if (!images.Scan(root, cancel, &error) || !images.Select((dir / name).string()))
        {
            std::cerr << "Missing image " << name << '\n';
            return 1;
        }
    }

    const auto siblings = dir / "siblings";
    std::filesystem::create_directories(siblings / "a");
    std::ofstream(siblings / "a" / "b.jpg");
    for (auto name : {"a\\b.jpg", "c.jpg", "d.jpg", "e.jpg", "f.jpg", "g.jpg"})
    {
        std::ofstream(siblings / name);
    }
    Folder neighbors;
    const auto literal = (siblings / "a\\b.jpg").string();
    const auto child = (siblings / "a" / "b.jpg").string();
    if (!neighbors.Scan(siblings.c_str(), cancel, &error, true) || neighbors.CurrentPath() != literal ||
        !neighbors.Select(child) || neighbors.CurrentPath() != child)
    {
        std::cerr << "A literal backslash must remain distinct from a directory separator.\n";
        return 1;
    }

    // From the final entry, wrap forward twice for each backward step.
    const std::vector<std::string> expected{literal, (siblings / "g.jpg").string(), (siblings / "c.jpg").string(),
                                            (siblings / "d.jpg").string(), (siblings / "f.jpg").string(),
                                            (siblings / "e.jpg").string()};
    if (neighbors.PreloadPaths() != expected || neighbors.CurrentPath() != child)
    {
        std::cerr << "Wrapped preload order or current selection changed.\n";
        return 1;
    }

    const auto composed = (siblings / "\xc3\xa9.png").string();
    const auto decomposed = (siblings / "e\xcc\x81.png").string();
    std::ofstream{composed};
    std::ofstream{decomposed};
    Folder unicode;
    if (!unicode.Scan(siblings.c_str(), cancel, &error) || !unicode.Select(composed) ||
        unicode.CurrentPath() != composed || !unicode.Select(decomposed) || unicode.CurrentPath() != decomposed)
    {
        std::cerr << "Canonically equivalent filenames must retain their original bytes.\n";
        return 1;
    }

    const auto cache_root = dir / "cache-test";
    std::filesystem::create_directories(cache_root / "good");
    std::filesystem::create_directory(cache_root / "gone");
    std::filesystem::create_directory(cache_root / "replaced");
    std::ofstream(cache_root / "good" / "match.jpe");
    Folder flat;
    if (!flat.Scan(cache_root.c_str(), cancel, &error) || flat.subfolders.size() != 3)
    {
        return 1;
    }
    std::filesystem::remove(cache_root / "gone");
    std::filesystem::remove(cache_root / "replaced");
    std::filesystem::create_directory_symlink(dir, cache_root / "replaced");
    std::ofstream(cache_root / "late.png");
    Folder children;
    std::vector<PlatformPath> streamed;
    if (!children.ScanSubfolders(flat.subfolders, cancel, &error,
                                 [&](PlatformPath path) { streamed.push_back(std::move(path)); }) ||
        !children.incomplete || streamed.size() != 1 || streamed.front() != (cache_root / "good" / "match.jpe").c_str())
    {
        std::cerr << "Cached search rescanned the root, followed a symlink or lost a partial failure.\n";
        return 1;
    }

    Folder baseline;
    if (!baseline.Scan(root, cancel, &error))
    {
        return 1;
    }
    std::ofstream(dir / "plain");
    for (const auto* name : {"notes.txt", "plain"})
    {
        Folder explicit_file;
        const auto path = dir / name;
        if (!explicit_file.Scan(path.c_str(), cancel, &error) || explicit_file.CurrentPath() != path ||
            explicit_file.files.Size() != baseline.files.Size() + 1)
        {
            std::cerr << "Expected the selected file and only image siblings.\n";
            return 1;
        }
    }

    Folder immediate;
    const auto direct = (dir / "without-extension").string();
    std::ofstream{direct};
    if (immediate.Scan(direct.c_str(), cancel, &error, false, [&](PlatformPath path) {
            if (path == direct)
            {
                g_cancellable_cancel(cancel);
            }
        }) || !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    {
        std::cerr << "Explicit path was not delivered before scanning siblings.\n";
        return 1;
    }
    g_clear_error(&error);
    g_cancellable_cancel(cancel);
    Folder cancelled;
    return cancelled.Scan(root, cancel, &error, true) || !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
}
