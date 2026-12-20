#include "ImageDecoder.h"
#include "LinuxFrameCache.h"

#include <atomic>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <jpeglib.h>
#include <png.h>
#include <sys/file.h>
#include <unistd.h>
#include <vector>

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

std::vector<std::uint8_t> MakeSolidPng(int width, int height, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                       std::uint8_t a)
{
    std::vector<std::uint8_t> output;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    png_set_write_fn(
        png, &output,
        [](png_structp ptr, png_bytep data, png_size_t length) {
            auto* buffer = static_cast<std::vector<std::uint8_t>*>(png_get_io_ptr(ptr));
            buffer->insert(buffer->end(), data, data + length);
        },
        nullptr);
    png_set_IHDR(png, info, width, height, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(width) * 4);
    for (int x = 0; x < width; ++x)
    {
        row[x * 4] = r;
        row[x * 4 + 1] = g;
        row[x * 4 + 2] = b;
        row[x * 4 + 3] = a;
    }
    for (int y = 0; y < height; ++y)
    {
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    return output;
}

std::vector<std::uint8_t> MakeSolidJpeg(int width, int height, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                        unsigned char orientation = 1)
{
    jpeg_compress_struct encoder{};
    jpeg_error_mgr errors{};
    encoder.err = jpeg_std_error(&errors);
    jpeg_create_compress(&encoder);
    unsigned char* data = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&encoder, &data, &size);
    encoder.image_width = width;
    encoder.image_height = height;
    encoder.input_components = 3;
    encoder.in_color_space = JCS_RGB;
    jpeg_set_defaults(&encoder);
    jpeg_set_quality(&encoder, 95, TRUE);
    jpeg_start_compress(&encoder, TRUE);
    if (orientation > 1)
    {
        const unsigned char exif[] = {'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0,
                                      0x12, 1, 3, 0, 1, 0, 0, 0, orientation, 0, 0, 0, 0, 0, 0, 0};
        jpeg_write_marker(&encoder, JPEG_APP0 + 1, exif, sizeof(exif));
    }
    std::vector<unsigned char> row(static_cast<std::size_t>(width) * 3);
    for (int x = 0; x < width; ++x)
    {
        row[x * 3] = r;
        row[x * 3 + 1] = g;
        row[x * 3 + 2] = b;
    }
    while (encoder.next_scanline < encoder.image_height)
    {
        JSAMPROW ptr = row.data();
        jpeg_write_scanlines(&encoder, &ptr, 1);
    }
    jpeg_finish_compress(&encoder);
    std::vector<std::uint8_t> result(data, data + size);
    jpeg_destroy_compress(&encoder);
    std::free(data);
    return result;
}

bool WriteBytes(const fs::path& path, const std::vector<std::uint8_t>& bytes)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

bool TestTargetDownscaling()
{
    const auto jpeg = MakeSolidJpeg(640, 320, 40, 120, 200, 6);
    const auto fitted_jpeg = DecodeImage(jpeg.data(), jpeg.size(), nullptr, {100, 100});
    if (!fitted_jpeg || fitted_jpeg->format() != PixelFormat::Bgr8 || fitted_jpeg->width() != 50 ||
        fitted_jpeg->height() != 100)
    {
        std::cerr << "Oriented JPEG target downscaling failed.\n";
        return false;
    }
    const auto& jpx = *fitted_jpeg->pixels();
    if (std::abs(jpx[0] - 200) > 6 || std::abs(jpx[1] - 120) > 6 || std::abs(jpx[2] - 40) > 6)
    {
        std::cerr << "Downscaled JPEG pixel color mismatch.\n";
        return false;
    }

    // Must not upscale small images.
    const auto small_png = MakeSolidPng(16, 12, 200, 100, 50, 128);
    const auto no_upscale = DecodeImage(small_png.data(), small_png.size(), nullptr, {500, 500});
    if (!no_upscale || no_upscale->width() != 16 || no_upscale->height() != 12)
    {
        std::cerr << "Small image should not be upscaled.\n";
        return false;
    }

    // Straight alpha must be preserved after PNG downscaling.
    const auto large_png = MakeSolidPng(120, 60, 200, 100, 50, 128);
    const auto fitted_png = DecodeImage(large_png.data(), large_png.size(), nullptr, {40, 40});
    if (!fitted_png || fitted_png->format() != PixelFormat::Rgba8 || fitted_png->width() != 40 ||
        fitted_png->height() != 20)
    {
        std::cerr << "PNG target downscaling failed.\n";
        return false;
    }
    const auto& ppx = *fitted_png->pixels();
    if (std::abs(ppx[0] - 200) > 3 || std::abs(ppx[1] - 100) > 3 || std::abs(ppx[2] - 50) > 3 ||
        std::abs(ppx[3] - 128) > 2)
    {
        std::cerr << "Downscaled PNG straight alpha mismatch: " << int(ppx[0]) << "," << int(ppx[1]) << ","
                  << int(ppx[2]) << "," << int(ppx[3]) << '\n';
        return false;
    }
    return true;
}

LinuxFrameCache::LoadResult RequestSync(LinuxFrameCache& cache, const std::string& path, ImageSize target)
{
    std::promise<LinuxFrameCache::LoadResult> promise;
    auto future = promise.get_future();
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    cache.Request(path, target, cancel, [&promise](LinuxFrameCache::LoadResult result) {
        promise.set_value(std::move(result));
    });
    return future.get();
}
} // namespace

int main()
{
    if (!TestTargetDownscaling())
    {
        return 1;
    }

    g_autofree char* root = g_dir_make_tmp("imgvw-cache-XXXXXX", nullptr);
    if (!root)
    {
        return 1;
    }
    TempDir temp{root};
    const auto xdg_cache = temp.root / "xdg-cache";
    const auto images_dir = temp.root / "images";
    fs::create_directories(xdg_cache);
    fs::create_directories(images_dir);
    g_setenv("XDG_CACHE_HOME", xdg_cache.c_str(), true);

    const auto img1 = images_dir / "one.png";
    const auto img2 = images_dir / "two.jpg";
    const auto img3 = images_dir / "three.png";
    if (!WriteBytes(img1, MakeSolidPng(100, 50, 10, 20, 30, 255)) ||
        !WriteBytes(img2, MakeSolidJpeg(200, 100, 180, 60, 20)) ||
        !WriteBytes(img3, MakeSolidPng(100, 50, 40, 80, 120, 255)))
    {
        return 1;
    }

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
        LinuxFrameCache::Options opts;
        opts.free_space_query = [](const std::string&) {
            return std::optional<std::uint64_t>{2ULL * 1024ULL * 1024ULL * 1024ULL};
        };
        LinuxFrameCache cache(opts);
        session_dir_copy = cache.SessionDirectory();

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

        // Request img1 and verify temp-file backing + mmap readback.
        const ImageSize target{50, 50};
        const auto res1 = RequestSync(cache, img1.string(), target);
        if (!res1.frame || !res1.frame->IsFileBacked() || res1.frame->width != 50 || res1.frame->height != 25 ||
            !fs::exists(res1.frame->backing_path))
        {
            std::cerr << "Foreground request did not store a temp-file-backed frame.\n";
            close(live_lock_fd);
            return 1;
        }

        // Synchronous lookup hits cache and maps pixels cleanly.
        const auto hit1 = cache.Lookup(img1.string(), target);
        if (!hit1 || !hit1->IsFileBacked())
        {
            std::cerr << "Lookup missed cached frame.\n";
            close(live_lock_fd);
            return 1;
        }
        g_autoptr(GBytes) mapped = hit1->MapBytes();
        if (!mapped || g_bytes_get_size(mapped) != 50U * 25U * 4U)
        {
            std::cerr << "MapBytes failed or returned wrong byte size.\n";
            close(live_lock_fd);
            return 1;
        }
        const auto* data = static_cast<const std::uint8_t*>(g_bytes_get_data(mapped, nullptr));
        if (data[0] != 10 || data[1] != 20 || data[2] != 30 || data[3] != 255)
        {
            std::cerr << "Mapped pixel data did not match decoded PNG.\n";
            close(live_lock_fd);
            return 1;
        }

        // Background preload caches img2 and img3 into temp files.
        cache.SetPreloadQueue({{img2.string(), target}, {img3.string(), target}});
        cache.WaitUntilIdle();
        const auto stats = cache.Snapshot();
        if (stats.frames != 3 || stats.bytes != cache.CachedBytes() || stats.preloaded != 2 ||
            stats.busy || stats.queued || stats.preloading || stats.decoded != 3)
        {
            std::cerr << "Unexpected preload statistics.\n";
            return 1;
        }
        if (cache.CachedCount() != 3 || !cache.Lookup(img2.string(), target) || !cache.Lookup(img3.string(), target))
        {
            std::cerr << "Background preloading did not populate expected entries.\n";
            close(live_lock_fd);
            return 1;
        }

        // Removing a path unlinks its temp file; already-mapped GBytes remains readable.
        const std::string backing1 = hit1->backing_path;
        cache.Remove(img1.string());
        if (fs::exists(backing1) || cache.Lookup(img1.string(), target).has_value() || data[0] != 10)
        {
            std::cerr << "Cache Remove failed or corrupted active mmap.\n";
            close(live_lock_fd);
            return 1;
        }

        // Modifying a cached file on disk invalidates its cache entry.
        if (!WriteBytes(img3, MakeSolidPng(80, 40, 1, 2, 3, 255)))
        {
            close(live_lock_fd);
            return 1;
        }
        if (cache.Lookup(img3.string(), target).has_value())
        {
            std::cerr << "Modified file was not invalidated on Lookup.\n";
            close(live_lock_fd);
            return 1;
        }

        cache.Clear();
        if (cache.CachedCount() != 0 || cache.CachedBytes() != 0)
        {
            std::cerr << "Clear did not empty the cache.\n";
            close(live_lock_fd);
            return 1;
        }
    }
    close(live_lock_fd);

    if (fs::exists(session_dir_copy))
    {
        std::cerr << "Session directory was not cleaned up on cache destruction.\n";
        return 1;
    }

    // Verify > 500 MiB free-space guard: at exactly 500 MiB, preloading skips and foreground falls back to memory.
    {
        std::atomic<std::uint64_t> fake_free{LinuxFrameCache::kDefaultMinimumFreeBytes};
        LinuxFrameCache::Options opts;
        opts.free_space_query = [&fake_free](const std::string&) {
            return std::optional<std::uint64_t>{fake_free.load()};
        };
        LinuxFrameCache cache(opts);
        const ImageSize target{50, 50};

        cache.SetPreloadQueue({{img1.string(), target}, {img2.string(), target}});
        cache.WaitUntilIdle();
        if (cache.CachedCount() != 0)
        {
            std::cerr << "Preload should not write temp files when free space is <= 500 MiB.\n";
            return 1;
        }

        const auto mem_res = RequestSync(cache, img1.string(), target);
        if (!mem_res.frame || mem_res.frame->IsFileBacked() || cache.CachedCount() != 0)
        {
            std::cerr << "Low-space foreground request should fall back to in-memory frame.\n";
            return 1;
        }
        g_autoptr(GBytes) mem_bytes = mem_res.frame->MapBytes();
        if (!mem_bytes || g_bytes_get_size(mem_bytes) != 50U * 25U * 4U)
        {
            std::cerr << "In-memory fallback frame did not produce valid bytes.\n";
            return 1;
        }

        // Now give just enough headroom above 500 MiB for 1 frame (5000 bytes), verifying LRU eviction on second frame.
        const std::uint64_t frame_bytes = 50U * 25U * 4U;
        fake_free.store(LinuxFrameCache::kDefaultMinimumFreeBytes + frame_bytes + 512);
        // Simulate real filesystem accounting: subtract currently cached bytes from fake_free.
        LinuxFrameCache::Options evict_opts;
        LinuxFrameCache* evict_ptr = nullptr;
        evict_opts.free_space_query = [&fake_free, &evict_ptr](const std::string&) {
            const auto used = evict_ptr ? evict_ptr->CachedBytes() : 0;
            const auto base_free = fake_free.load();
            return std::optional<std::uint64_t>{base_free > used ? base_free - used : 0};
        };
        LinuxFrameCache evict_cache(evict_opts);
        evict_ptr = &evict_cache;

        const auto a = RequestSync(evict_cache, img1.string(), target);
        const auto b = RequestSync(evict_cache, img3.string(), {50, 50});
        if (!a.frame || !a.frame->IsFileBacked() || !b.frame || !b.frame->IsFileBacked() ||
            evict_cache.CachedCount() != 1 || evict_cache.Lookup(img1.string(), target).has_value() ||
            !evict_cache.Lookup(img3.string(), {50, 50}).has_value())
        {
            std::cerr << "Priority LRU eviction did not preserve the 500 MiB free-space floor.\n";
            return 1;
        }
    }

    return 0;
}
