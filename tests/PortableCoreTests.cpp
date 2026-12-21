#include "AppCommand.h"
#include "Result.h"
#include "ExifOrientation.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgFileList.h"
#include "ImgResampler.h"
#include "SlideSequence.h"
#include "SlideShowStateMachine.h"

#include <cstdint>
#include <iostream>
#include <memory>
#include <set>
#include <vector>

namespace
{
int failures;

void Check(bool condition, const char* description)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << description << '\n';
        ++failures;
    }
}

PlatformPath Path(const std::string& ascii)
{
    return PlatformPath::NativeString(ascii.begin(), ascii.end());
}

void TestPortableContracts()
{
    const AppError error{ErrorDomain::Decoder, ErrorCode::DecodeFailed, 1LL << 40, "decode failed"};
    const auto failed = Result<int>::Failure(error);
    Check(!failed && failed.Error().domain == ErrorDomain::Decoder && failed.Error().code == ErrorCode::DecodeFailed &&
              failed.Error().native_code == (1LL << 40) && failed.Error().message == "decode failed",
          "portable errors preserve diagnostics");
    auto result = Result<std::unique_ptr<int>>::Success(std::make_unique<int>(7));
    Check(result && *result.Value() == 7, "results support move-only values");
    Check(Result<void>::Success() && !Result<void>::Failure(error), "void results represent success and failure");

    const auto path = Path("/images/A.jpg");
    Check(path.Filename() == Path("A.jpg") && path.Parent() == Path("/images") && path.Extension() == Path(".jpg"),
          "path components preserve case");
    Check(Path("/a").Parent() == Path("/") && Path(".hidden").Extension().Empty(), "root and dotfile handling");
    Check(path < Path("/images/a.jpg") && Path("/images/a.jpg") < Path("/images/B.jpg") &&
              Path("/images/z.jpg") < Path("/images/a/child.jpg"),
          "case ties preserve identity and parent files precede children");
#ifdef _WIN32
    Check(PlatformPath(L"C:\\photo.jpg").Parent() == L"C:\\", "drive root retains separator");
#else
    const PlatformPath raw("/a\\b\xff.jpg");
    Check(raw.Filename() == "a\\b\xff.jpg" && raw.DisplayUtf8() == "/a\\b\xef\xbf\xbd.jpg" &&
              raw.ToNativeString() == "/a\\b\xff.jpg",
          "invalid bytes and backslashes survive display conversion");
    const std::string utf8 = "\xc3\xa9\xf0\x9f\x8c\x8d";
    Check(PlatformPath::FromNative(utf8).DisplayUtf8() == utf8, "valid UTF-8 survives display conversion");
#endif
    Check(AppCommand::Next != AppCommand::Previous, "application commands are distinct");
}

void TestImageGeometry()
{
    ImageSize result;
    Check(CalculateFitWithoutUpscaling({4000, 3000}, {800, 800}, &result), "fit accepts valid sizes");
    Check(result.width == 800 && result.height == 600, "fit preserves aspect ratio");
    Check(CalculateFitWithoutUpscaling({320, 200}, {800, 600}, &result), "fit accepts smaller images");
    Check(result.width == 320 && result.height == 200, "fit does not upscale");
    Check(!CalculateFitWithoutUpscaling({0, 200}, {800, 600}, &result), "fit rejects an invalid source");

    std::size_t stride{};
    Check(CalculatePackedStride(3, 3, 4, &stride) && stride == 12, "stride applies alignment");
    Check(CalculatePackedStride(4, 4, 1, &stride) && stride == 16, "stride supports packed RGBA");
    Check(!CalculatePackedStride(0, 4, 1, &stride), "stride rejects invalid dimensions");
}

void TestImageFrame()
{
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(24, 0x7f);
    auto frame = ImageFrame::Create(3, 2, 12, PixelFormat::Bgr8, RowOrder::BottomUp, pixels);
    Check(frame.has_value(), "frame accepts a valid padded buffer");
    Check(frame && frame->width() == 3 && frame->height() == 2, "frame preserves dimensions");
    Check(frame && frame->pixels()->data() == pixels->data(), "frame shares immutable pixel ownership");

    Check(!ImageFrame::Create(3, 2, 8, PixelFormat::Bgr8, RowOrder::TopDown, pixels), "frame rejects a short stride");
    auto short_pixels = std::make_shared<ImageFrame::PixelBuffer>(15);
    Check(!ImageFrame::Create(2, 2, 8, PixelFormat::Rgba8, RowOrder::TopDown, short_pixels),
          "frame rejects a short pixel buffer");
}

void TestFileList()
{
    ImgFileList files(7);
    Check(files.PreloadPaths().empty(), "empty list has no preloads");
    files.Add(Path("b.jpg"));
    Check(files.PreloadPaths().empty(), "single image is never its own preload");
    files.Add(Path("a.jpg"));
    files.Add(Path("c.jpg"));
    Check(files.CurrentPath() == Path("a.jpg"), "navigation uses stable ordering");

    Check(files.PreloadPaths() == std::vector<PlatformPath>{Path("b.jpg"), Path("c.jpg")},
          "preloads wrap from the first image");
    std::set<PlatformPath> visited;
    for (int index = 0; index < 3; ++index)
    {
        Check(files.MoveToRandom(), "random navigation succeeds");
        visited.insert(files.CurrentPath());
    }
    Check(visited.size() == 3, "random navigation visits each item");
}

void TestExifOrientation()
{
    const unsigned char exif[] = {'E', 'x', 'i',  'f',  0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0,
                                  1,   0,   0x12, 0x01, 3, 0, 1,   0,   0,  0, 6, 0, 0, 0};
    Check(exif::GetOrientation(exif, sizeof(exif)) == 6, "EXIF parser reads orientation");
}

void TestSlideShow()
{
    for (unsigned int value : {0U, 124U, 126U, 10001U, 0xffffffffU})
    {
        Check(SlideShowStateMachine(value).interval() == 1750, "invalid saved interval uses default");
    }
    for (unsigned int value : {125U, 1625U, 10000U})
    {
        Check(SlideShowStateMachine(value).interval() == value, "valid saved interval restored");
    }
    SlideShowStateMachine show;
    Check(show.OnTimer() == SlideShowNavigation::None, "stopped slideshow ignores timers");
    Check(show.IncreaseSpeed() && show.interval() == 1625, "faster playback shortens the interval by 125 ms");
    Check(show.DecreaseSpeed() && show.interval() == 1750, "slower playback lengthens the interval by 125 ms");
    show.Start(SlideShowMode::Sequential);
    show.SetInterval(250);
    Check(show.IncreaseSpeed() && !show.IncreaseSpeed() && show.interval() == 125, "minimum slideshow interval");
    show.OnDisplaySelection(true, false);
    Check(show.OnTimer() == SlideShowNavigation::None, "slideshow waits for decoding");
    Check(show.OnImageReady() && show.OnTimer() == SlideShowNavigation::Sequential, "ready slide advances in order");

    ImgFileList files(42);
    files.Add(Path("a"));
    files.Add(Path("b"));
    files.Add(Path("c"));
    files.MoveToLast();
    Check((files.MoveToNext() || files.MoveToFirst()) && files.CurrentPath() == Path("a"), "sequential playback wraps");
    show.Start(SlideShowMode::Random);
    Check(show.interval() == 125, "switching modes preserves speed");
    show.SetInterval(9875);
    Check(show.DecreaseSpeed() && !show.DecreaseSpeed() && show.interval() == 10000, "maximum slideshow interval");
    Check(show.OnTimer() == SlideShowNavigation::Random, "switch to shuffled playback");
    files.BeginRandomCycle();
    std::set<PlatformPath> seen{files.CurrentPath()};
    for (std::size_t i = 1; i < files.Size(); ++i)
    {
        Check(files.MoveToRandom() && seen.insert(files.CurrentPath()).second, "each slide appears once per cycle");
    }
    const auto last = files.CurrentPath();
    Check(files.MoveToRandom() && files.CurrentPath() != last, "cycle boundary avoids repeats");
    show.Stop();
    Check(show.OnTimer() == SlideShowNavigation::None, "stopping cancels playback");
}

void TestMultiMonitorSlides()
{
    ImgFileList files(42);
    files.Add(Path("a"));
    files.Add(Path("b"));
    SlideSequence slides;
    slides.Start(files, 2);
    Check(slides.Select(files, 1, false) && files.CurrentPath() == Path("b"), "second monitor starts with next image");
    slides.Restore(files);
    Check(files.CurrentPath() == Path("a"), "secondary display preserves primary selection");
    slides.Rotate(files);
    Check(slides.Path(0) == Path("b") && slides.Path(1) == Path("a"), "two images swap on two monitors");

    files.Add(Path("c"));
    slides.Start(files, 2);
    slides.Select(files, 1, false);
    slides.Restore(files);
    Check(slides.NextTarget() == 0 && slides.Select(files, 0, false) && files.CurrentPath() == Path("c"),
          "primary advances past the secondary image");
    Check(slides.NextTarget() == 1 && slides.Select(files, 1, false) && files.CurrentPath() == Path("a"),
          "secondary wraps to the first image");
    slides.Restore(files);
    Check(slides.NextTarget() == 0 && files.CurrentPath() == Path("c"), "round robin returns to primary");

    files.Add(Path("d"));
    files.BeginRandomCycle();
    slides.Start(files, 3);
    for (std::size_t i = 1; i <= 30; ++i)
    {
        const auto index = i % 3;
        const auto previous = slides.Path(index);
        Check(slides.Select(files, index, true), "random selection succeeds across shuffle cycles");
        Check(slides.Path(index) != previous, "target receives a new slide");
        slides.Restore(files);
        Check(std::set<PlatformPath>{slides.Path(0), slides.Path(1), slides.Path(2)}.size() == 3,
              "random playback excludes visible images");
    }
}

void TestResampler()
{
    const std::uint8_t source[] = {255, 0, 0, 255, 0, 0, 255, 0};
    ImgResampler::Result result;
    Check(ImgResampler::DownscaleRgba8(source, sizeof(source), 2, 1, 1, 1, ImgResampler::AlphaMode::Straight, &result),
          "resampler downscales RGBA");
    Check(result.pixels == std::vector<std::uint8_t>({128, 0, 0, 128}), "resampler filters premultiplied color");
}
} // namespace

int main()
{
    TestPortableContracts();
    TestImageGeometry();
    TestImageFrame();
    TestFileList();
    TestExifOrientation();
    TestSlideShow();
    TestMultiMonitorSlides();
    TestResampler();

    if (failures != 0)
    {
        std::cerr << failures << " portable core assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All portable core tests passed.\n";
    return 0;
}
