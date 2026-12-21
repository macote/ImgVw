#include "LinuxPixelStore.h"

#include <glib.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <limits>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace
{
std::string DefaultCacheBaseDirectory()
{
    const char* env = g_getenv("XDG_CACHE_HOME");
    if (env && g_path_is_absolute(env))
    {
        g_autofree char* dir = g_build_filename(env, "imgvw", nullptr);
        return dir;
    }
    const char* cache = g_get_user_cache_dir();
    if (cache && g_path_is_absolute(cache))
    {
        g_autofree char* dir = g_build_filename(cache, "imgvw", nullptr);
        return dir;
    }
    g_autofree char* fallback = g_build_filename(g_get_home_dir(), ".cache", "imgvw", nullptr);
    return fallback;
}

std::optional<std::uint64_t> DefaultFreeSpaceQuery(const std::string& directory)
{
    struct statvfs fs{};
    if (statvfs(directory.c_str(), &fs) != 0)
    {
        return std::nullopt;
    }
    const auto block_size = static_cast<std::uint64_t>(fs.f_frsize ? fs.f_frsize : fs.f_bsize);
    const auto avail_blocks = static_cast<std::uint64_t>(fs.f_bavail);
    if (block_size == 0)
    {
        return 0;
    }
    if (avail_blocks > std::numeric_limits<std::uint64_t>::max() / block_size)
    {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return avail_blocks * block_size;
}

void RemoveDirectoryContents(const std::string& dir_path)
{
    g_autoptr(GDir) dir = g_dir_open(dir_path.c_str(), 0, nullptr);
    if (!dir)
    {
        return;
    }
    while (const char* name = g_dir_read_name(dir))
    {
        g_autofree char* child = g_build_filename(dir_path.c_str(), name, nullptr);
        g_unlink(child);
    }
    g_rmdir(dir_path.c_str());
}

void ReapStaleSessions(const std::string& base_dir)
{
    g_autoptr(GDir) dir = g_dir_open(base_dir.c_str(), 0, nullptr);
    if (!dir)
    {
        return;
    }
    while (const char* name = g_dir_read_name(dir))
    {
        if (!g_str_has_prefix(name, "session-"))
        {
            continue;
        }
        g_autofree char* session_path = g_build_filename(base_dir.c_str(), name, nullptr);
        if (g_file_test(session_path, G_FILE_TEST_IS_SYMLINK) || !g_file_test(session_path, G_FILE_TEST_IS_DIR))
        {
            continue;
        }
        g_autofree char* lock_path = g_build_filename(session_path, ".lock", nullptr);
        const int fd = open(lock_path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
        {
            continue;
        }
        const bool unlocked = flock(fd, LOCK_EX | LOCK_NB) == 0;
        if (unlocked)
        {
            RemoveDirectoryContents(session_path);
        }
        close(fd);
    }
}

bool WriteAll(int fd, const std::uint8_t* data, std::size_t size)
{
    std::size_t written = 0;
    while (written < size)
    {
        const ssize_t count = write(fd, data + written, size - written);
        if (count < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        if (count == 0)
        {
            errno = EIO;
            return false;
        }
        written += static_cast<std::size_t>(count);
    }
    return true;
}

AppError IoError(int code)
{
    return {ErrorDomain::FileSystem, ErrorCode::IoFailure, code, g_strerror(code)};
}

Result<PixelBufferLease> MapFile(const std::string& path, std::size_t size)
{
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
    {
        return Result<PixelBufferLease>::Failure(IoError(errno));
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size <= 0 || static_cast<std::uint64_t>(st.st_size) != size)
    {
        close(fd);
        return Result<PixelBufferLease>::Failure(
            {ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "Cached frame file is invalid."});
    }
    void* data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    const int code = errno;
    close(fd);
    if (data == MAP_FAILED)
    {
        return Result<PixelBufferLease>::Failure(IoError(code));
    }
    madvise(data, size, MADV_WILLNEED);
    std::shared_ptr<const std::uint8_t> mapped(static_cast<std::uint8_t*>(data),
                                               [size](void* ptr) { munmap(ptr, size); });
    return Result<PixelBufferLease>::Success({std::move(mapped), size});
}
} // namespace

LinuxPixelStore::LinuxPixelStore(Options options) : options_(std::move(options))
{
    if (options_.base_directory.empty())
    {
        options_.base_directory = DefaultCacheBaseDirectory();
    }
    if (!options_.free_space_query)
    {
        options_.free_space_query = DefaultFreeSpaceQuery;
    }
    if (g_mkdir_with_parents(options_.base_directory.c_str(), 0700) != 0)
    {
        return;
    }
    ReapStaleSessions(options_.base_directory);

    g_autofree char* tmpl = g_build_filename(options_.base_directory.c_str(), "session-XXXXXX", nullptr);
    char* created = g_mkdtemp_full(tmpl, 0700);
    if (!created)
    {
        return;
    }
    session_dir_ = created;

    g_autofree char* lock_path = g_build_filename(session_dir_.c_str(), ".lock", nullptr);
    lock_fd_ = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd_ < 0 || flock(lock_fd_, LOCK_EX | LOCK_NB) != 0)
    {
        if (lock_fd_ >= 0)
        {
            close(lock_fd_);
            lock_fd_ = -1;
        }
        RemoveDirectoryContents(session_dir_);
        session_dir_.clear();
    }
}

LinuxPixelStore::~LinuxPixelStore()
{
    if (session_dir_.empty())
    {
        return;
    }
    RemoveDirectoryContents(session_dir_);
    if (lock_fd_ >= 0)
    {
        close(lock_fd_);
        lock_fd_ = -1;
    }
    session_dir_.clear();
}

bool LinuxPixelStore::HasSpaceFor(std::size_t bytes) const
{
    if (session_dir_.empty())
    {
        return false;
    }
    const auto available = options_.free_space_query(session_dir_);
    if (!available || *available <= options_.min_free_bytes)
    {
        return false;
    }
    return (*available - options_.min_free_bytes) >= static_cast<std::uint64_t>(bytes);
}

Result<StoredFrameHandle> LinuxPixelStore::Store(const ImageFrame& frame)
{
    if (session_dir_.empty())
    {
        return Result<StoredFrameHandle>::Failure(
            {ErrorDomain::FileSystem, ErrorCode::IoFailure, 0, "Cache directory unavailable."});
    }
    const auto id = next_file_id_++;
    StoredFrameHandle handle(frame);
    handle.memory_frame.reset();
    handle.token = session_dir_ + "/f-" + std::to_string(id) + ".raw";
    handle.map = [path = handle.token, size = handle.byte_size] { return MapFile(path, size); };
    const int fd = open(handle.token.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        return Result<StoredFrameHandle>::Failure(IoError(errno));
    }
    const auto& pixels = *frame.pixels();
    const bool ok = WriteAll(fd, pixels.data(), pixels.size());
    const int code = errno;
    if (close(fd) != 0 || !ok)
    {
        const auto error = IoError(ok ? errno : code);
        g_unlink(handle.token.c_str());
        return Result<StoredFrameHandle>::Failure(error);
    }
    return Result<StoredFrameHandle>::Success(std::move(handle));
}

bool LinuxPixelStore::Available(const StoredFrameHandle& handle) const
{
    return g_file_test(handle.token.c_str(), G_FILE_TEST_IS_REGULAR);
}

void LinuxPixelStore::Release(const StoredFrameHandle& handle)
{
    g_unlink(handle.token.c_str());
}
