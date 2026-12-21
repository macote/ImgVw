#include "LinuxPixelStore.h"

#include <glib.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace
{
namespace fs = std::filesystem;

struct TempDir
{
    fs::path root;

    ~TempDir()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

} // namespace

int main()
{
    g_autofree char* root = g_dir_make_tmp("imgvw-cache-XXXXXX", nullptr);
    if (!root)
    {
        return 1;
    }
    TempDir temp{root};
    const auto xdg_cache = temp.root / "xdg-cache";
    g_setenv("XDG_CACHE_HOME", xdg_cache.c_str(), true);

    // Create one stale (unlocked) session dir and one active (locked) session dir to verify reaping.
    const auto base = xdg_cache / "imgvw";
    const auto stale_session = base / "session-stale";
    const auto live_session = base / "session-live";
    fs::create_directories(stale_session);
    fs::create_directories(live_session);
    std::ofstream(stale_session / ".lock") << "";
    std::ofstream(stale_session / "f-1.raw") << "stale";
    const int live_lock_fd = open((live_session / ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (live_lock_fd < 0 || flock(live_lock_fd, LOCK_EX | LOCK_NB) != 0)
    {
        return 1;
    }

    std::string session_dir_copy;
    {
        LinuxPixelStore store({});
        session_dir_copy = store.SessionDirectory();
        if (fs::exists(stale_session) || !fs::exists(live_session))
        {
            std::cerr << "Stale session reaping did not behave as expected.\n";
            close(live_lock_fd);
            return 1;
        }
        if (session_dir_copy.find((base / "session-").string()) != 0)
        {
            std::cerr << "Cache session directory was not created under $XDG_CACHE_HOME/imgvw.\n";
            close(live_lock_fd);
            return 1;
        }

        struct statvfs fs_info{};
        if (statvfs(session_dir_copy.c_str(), &fs_info) != 0)
        {
            return 1;
        }
        const auto available = fs_info.f_bavail * static_cast<std::uint64_t>(fs_info.f_frsize);
        if (store.HasSpaceFor(1) != (available > LinuxPixelStore::kDefaultMinimumFreeBytes))
        {
            std::cerr << "Free-space guard differs from statvfs.\n";
            return 1;
        }
        auto pixels = std::make_shared<ImageFrame::PixelBuffer>(4, 42);
        auto frame = ImageFrame::Create(1, 1, 4, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
        auto stored = store.Store(*frame);
        if (!stored || !store.Available(*stored))
        {
            return 1;
        }
        auto lease = stored->MapReadOnly();
        store.Release(*stored);
        if (!lease || lease->size() != 4 || lease->data()[0] != 42 || store.Available(*stored) || stored->MapReadOnly())
        {
            std::cerr << "Only pre-existing mappings should survive unlink.\n";
            return 1;
        }
    }
    close(live_lock_fd);

    if (fs::exists(session_dir_copy))
    {
        std::cerr << "Session directory was not cleaned up on store destruction.\n";
        return 1;
    }

    return 0;
}
