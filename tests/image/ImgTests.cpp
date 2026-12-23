#include "ColorProfile.h"
#include "ColorTransform.h"
#include "CompatibleDeviceContext.h"
#include "ImgCache.h"
#include "ImgGDIItem.h"
#include "HeifDecoder.h"
#include "ImgHEIFItem.h"
#include "ImgItemHelper.h"
#include "ImgJPEGDecoder.h"
#include "ImgJPEGItem.h"
#include "ImgPNGItem.h"
#include "SelectedGdiObject.h"
#include "../support/JpegFixture.h"
#include "../support/JpegSamples.h"
#include "../support/PngSamples.h"
#include "../support/RasterSamples.h"
#include "../support/TempFile.h"
#include "../support/TestHarness.h"

#include <windows.h>
#include <lcms2.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

int RunPngDecoderTests();

namespace
{
HANDLE WINAPI FailLoadedEventCreate(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCWSTR)
{
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return nullptr;
}

BOOL WINAPI FailLoadedEventSignal(HANDLE)
{
    SetLastError(ERROR_WRITE_FAULT);
    return FALSE;
}

BOOL WINAPI FailLoadedEventReset(HANDLE)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}

class CompletionTestImgItem final : public ImgItem
{
  public:
    CompletionTestImgItem(LoadedEventCreate createevent, LoadedEventSignal signalevent, LoadedEventReset resetevent)
        : ImgItem(L"completion-test.png", 800, 600, createevent, signalevent, resetevent)
    {
    }

    void Load() override
    {
        SetStatus(Status::Loading);
        SignalLoadComplete();
    }
};

void TestImgCacheKeyUsesViewport()
{
    const ImgCacheKey first{L"C:\\images\\photo.jpg", 800, 600};
    const ImgCacheKey same{L"C:\\images\\photo.jpg", 800, 600};
    const ImgCacheKey wider{L"C:\\images\\photo.jpg", 1024, 600};
    const ImgCacheKey taller{L"C:\\images\\photo.jpg", 800, 768};
    const ImgCacheKey other_path{L"C:\\images\\other.jpg", 800, 600};

    Check(!(first < same) && !(same < first), "matching cache keys compare equivalent");
    Check(first < wider || wider < first, "cache key includes target width");
    Check(first < taller || taller < first, "cache key includes target height");
    Check(first < other_path || other_path < first, "cache key includes filepath");
}

void TestImgItemLoadCompletionResults()
{
    CompletionTestImgItem creation_failure(FailLoadedEventCreate, SetEvent, ResetEvent);
    const auto creation_result = creation_failure.loadcompletionresult();
    Check(creation_result.status == ImgItem::LoadCompletionStatus::EventCreationFailed &&
              creation_result.win32_error == ERROR_NOT_ENOUGH_MEMORY,
          "image item preserves loaded-event creation failures");
    creation_failure.Load();
    Check(creation_failure.loadcompletionresult().status == ImgItem::LoadCompletionStatus::EventCreationFailed,
          "signaling an unavailable loaded event preserves its creation failure");

    CompletionTestImgItem signal_failure(CreateEventW, FailLoadedEventSignal, ResetEvent);
    signal_failure.Load();
    const auto signal_result = signal_failure.loadcompletionresult();
    Check(signal_result.status == ImgItem::LoadCompletionStatus::SignalFailed &&
              signal_result.win32_error == ERROR_WRITE_FAULT,
          "image item preserves loaded-event signal failures");

    CompletionTestImgItem reset_failure(CreateEventW, SetEvent, FailLoadedEventReset);
    reset_failure.Load();
    Check(reset_failure.loadcompletionresult().Succeeded(), "image item reports a successful load signal");
    reset_failure.Unload();
    const auto reset_result = reset_failure.loadcompletionresult();
    Check(reset_result.status == ImgItem::LoadCompletionStatus::ResetFailed &&
              reset_result.win32_error == ERROR_INVALID_HANDLE,
          "image item preserves loaded-event reset failures");

    CompletionTestImgItem success(CreateEventW, SetEvent, ResetEvent);
    success.Load();
    Check(success.loadcompletionresult().Succeeded(), "image item exposes successful load completion");
    success.Unload();
    Check(success.loadcompletionresult().status == ImgItem::LoadCompletionStatus::Pending,
          "image item returns to pending completion after unload");
}

void TestRasterDisplay()
{
    const auto composite = [](SamplePixel p)
    {
        return RGB((p.red * p.alpha + 127) / 255, (p.green * p.alpha + 127) / 255, (p.blue * p.alpha + 127) / 255);
    };
    for (const auto& sample : kRasterSamples)
    {
        const std::string name(sample.name);
        std::wstring path = L"tests/fixtures/" + std::wstring(name.begin(), name.end());
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            path = L"../" + path;
        }
        ImgGDIItem item(path, 512, 512);
        item.Load();
        const auto state = item.GetDisplayState();
        Check(state.frame && state.frame->width() == sample.width && state.frame->height() == sample.height &&
                  state.hasfilesize && item.loadcompletionresult().Succeeded(), sample.name);
        if (state.frame)
        {
            const auto bitmap = state.frame->GetBitmap();
            CompatibleDeviceContext dc(CreateCompatibleDC(nullptr));
            SelectedGdiObject selected(dc.get(), bitmap.bitmap());
            Check(GetPixel(dc.get(), 0, 0) == composite(sample.first) &&
                      GetPixel(dc.get(), sample.width - 1, sample.height - 1) == composite(sample.last), sample.name);
        }
        ImgGDIItem small(path, 1, 1);
        small.Load();
        const auto fitted = small.GetDisplayState();
        Check(fitted.frame && fitted.frame->width() == 1 && fitted.frame->height() == 1 &&
                  fitted.imagewidth == sample.width && fitted.imageheight == sample.height, sample.name);
    }
}

void TestGdiItemPreservesTopRowOrientation()
{
    const auto bmp_path = TempPath(L"imgvw_orientation.bmp");
    const std::vector<unsigned char> bmp = {
        'B', 'M', 62, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 1, 0, 0, 0, 2,   0, 0, 0, 1, 0, 24,  0, 0, 0,
        0,   0,   8,  0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 255, 0, 0, 0,
    };
    WriteBytes(bmp_path, bmp);

    ULONG_PTR gdiplus_token{};
    Gdiplus::GdiplusStartupInput gdiplus_startup_input;
    Check(Gdiplus::GdiplusStartup(&gdiplus_token, &gdiplus_startup_input, nullptr) == Gdiplus::Ok,
          "GDI+ starts for GDI item orientation test");

    ImgGDIItem item(bmp_path, 1, 2);
    item.Load();
    Check(item.status() == ImgItem::Status::Ready, "GDI item loads orientation test BMP");
    Check(item.loadcompletionresult().Succeeded(), "GDI item publishes load completion through ImgItem");

    const auto display_state = item.GetDisplayState();
    Check(display_state.status == ImgItem::Status::Ready && display_state.frame != nullptr,
          "GDI item publishes a complete display frame");
    Check(display_state.imagewidth == 1 && display_state.imageheight == 2,
          "GDI item publishes intrinsic image dimensions");
    Check(display_state.hasfilesize && display_state.filesize == bmp.size(), "GDI item publishes the source file size");
    if (display_state.frame != nullptr)
    {
        Check(display_state.frame->width() == 1 && display_state.frame->height() == 2 &&
                  display_state.frame->offsetx() == 0 && display_state.frame->offsety() == 0,
              "published display frame contains coherent geometry");
        item.Unload();
        const auto unloaded_state = item.GetDisplayState();
        Check(unloaded_state.status == ImgItem::Status::Queued && unloaded_state.frame == nullptr,
              "unloading removes the published frame");
        Check(unloaded_state.imagewidth == 0 && unloaded_state.imageheight == 0 && !unloaded_state.hasfilesize,
              "unloading clears published image information");

        const auto bitmap = display_state.frame->GetBitmap();
        CompatibleDeviceContext dc(CreateCompatibleDC(nullptr));
        Check(dc.valid(), "orientation test memory DC is created");
        if (dc.valid())
        {
            SelectedGdiObject selected_bitmap(dc.get(), bitmap.bitmap());
            Check(selected_bitmap.valid(), "orientation test bitmap is selected");
            Check(GetPixel(dc.get(), 0, 0) == RGB(255, 0, 0), "GDI item top row remains the image top row");
        }
        Check(display_state.frame->buffersize() > 0, "captured display frame remains valid after unload");
    }

    if (gdiplus_token != 0)
    {
        TestRasterDisplay();
        Gdiplus::GdiplusShutdown(gdiplus_token);
    }
    DeleteFileW(bmp_path.c_str());
}

void TestHeifDisplay()
{
    const auto check_image = [](const wchar_t* name, int width, int height, COLORREF first, COLORREF last)
    {
        std::wstring path = std::wstring(L"tests/fixtures/") + name;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            path = L"../" + path;
        }
        ImgHEIFItem item(path, 16, 16);
        item.Load();
        const auto state = item.GetDisplayState();
        Check(item.supportsloadingprogress() && item.loadcompletionresult().Succeeded(),
              "HEIF supports progress and signals completion");
        Check(state.frame && state.frame->width() == width / 2 && state.frame->height() == height / 2 &&
                  state.imagewidth == width && state.imageheight == height && state.hasfilesize,
              "HEIF uses cropped and oriented source dimensions");
        if (state.frame)
        {
            const auto bitmap = state.frame->GetBitmap();
            CompatibleDeviceContext dc(CreateCompatibleDC(nullptr));
            SelectedGdiObject selected(dc.get(), bitmap.bitmap());
            const auto matches = [](COLORREF actual, COLORREF expected)
            {
                return actual != CLR_INVALID && std::abs(GetRValue(actual) - GetRValue(expected)) <= 1 &&
                       std::abs(GetGValue(actual) - GetGValue(expected)) <= 1 &&
                       std::abs(GetBValue(actual) - GetBValue(expected)) <= 1;
            };
            Check(matches(GetPixel(dc.get(), 0, 0), first) &&
                      matches(GetPixel(dc.get(), width / 2 - 1, height / 2 - 1), last),
                  "HEIF bitmap applies color, orientation and alpha once");
        }
    };
    check_image(L"two-colors.heic", 32, 24, RGB(255, 0, 0), RGB(0, 0, 128));
    check_image(L"rotated.heic", 24, 32, RGB(0, 0, 128), RGB(255, 0, 0));
    check_image(L"mirrored.heif", 32, 24, RGB(0, 0, 128), RGB(255, 0, 0));
    check_image(L"linear-rgb.heic", 32, 24, RGB(188, 137, 99), RGB(94, 69, 50));

    // The pinned Windows decoder includes HEVC only. Distinguish a missing codec from damaged data.
    std::ifstream av1_input("tests/fixtures/av1.avif", std::ios::binary);
    if (!av1_input)
    {
        av1_input.open("../tests/fixtures/av1.avif", std::ios::binary);
    }
    const std::vector<char> av1(std::istreambuf_iterator<char>{av1_input}, {});
    const auto unsupported = DecodeHeif(av1.data(), av1.size());
    Check(!unsupported && unsupported.Error().code == ErrorCode::UnsupportedFormat &&
              unsupported.Error().native_code != 0, "HEIF reports an unavailable decoder");

    const auto path = TempPath(L"imgvw_truncated.heic");
    WriteBytes(path, {0, 0, 0, 24, 'f', 't', 'y', 'p', 'h', 'e', 'i', 'c'});
    ImgHEIFItem invalid(path, 64, 64);
    invalid.Load();
    const auto state = invalid.GetDisplayState();
    Check(!state.frame && !state.errormessage.empty() && invalid.loadcompletionresult().Succeeded(),
          "Truncated HEIF returns a diagnostic and signals completion");
    DeleteFileW(path.c_str());
}

void TestPngDisplay()
{
    const auto path = TempPath(L"imgvw_display.png");
    const auto check_pixel = [&](const png_samples::Bytes& bytes, int target, int source_width, COLORREF expected)
    {
        WriteBytes(path, bytes);
        ImgPNGItem item(path, target, target);
        item.Load();
        const auto state = item.GetDisplayState();
        Check(state.frame && state.imagewidth == source_width && state.imageheight == 1 &&
                  state.frame->width() == 1 && state.frame->height() == 1 && state.filesize == bytes.size(),
              "PNG reports original and fitted dimensions and file size");
        if (state.frame)
        {
            const auto bitmap = state.frame->GetBitmap();
            CompatibleDeviceContext dc(CreateCompatibleDC(nullptr));
            SelectedGdiObject selected(dc.get(), bitmap.bitmap());
            const auto pixel = GetPixel(dc.get(), 0, 0);
            Check(pixel != CLR_INVALID && std::abs(GetRValue(pixel) - GetRValue(expected)) <= 1 &&
                      std::abs(GetGValue(pixel) - GetGValue(expected)) <= 1 &&
                      std::abs(GetBValue(pixel) - GetBValue(expected)) <= 1,
                  "PNG bitmap composites color-managed samples over black exactly once");
        }
    };
    check_pixel(png_samples::TransparentEdge(), 1, 2, RGB(128, 0, 0));
    check_pixel(png_samples::MakePng(png_samples::Metadata::Icc, PNG_COLOR_TYPE_PALETTE, 8, PNG_INTERLACE_ADAM7),
                64, 1, RGB(57, 41, 30));
    check_pixel(png_samples::MakePng(png_samples::Metadata::None, PNG_COLOR_TYPE_RGB, 16, PNG_INTERLACE_NONE),
                64, 1, RGB(128, 64, 32));

    WriteBytes(path, {137, 80, 78, 71, 13, 10, 26, 10});
    ImgPNGItem invalid(path, 1, 1);
    invalid.Load();
    Check(!invalid.GetDisplayState().frame && invalid.loadcompletionresult().Succeeded(),
          "Truncated PNG finishes without publishing a bitmap");
    DeleteFileW(path.c_str());
}

void TestJpegDisplay(const std::vector<unsigned char>& profile)
{
    const auto path = TempPath(L"imgvw_display.jpe");
    CompatibleDeviceContext dc(CreateCompatibleDC(nullptr));
    for (int i = 0; i < 16; ++i)
    {
        const int orientation = i % 8 + 1;
        WriteBytes(path, jpeg_samples::Oriented(orientation, i >= 8));
        ImgJPEGItem item(path, 64, 64);
        item.Load();
        const auto state = item.GetDisplayState();
        const int width = orientation < 5 ? 3 : 2;
        Check(state.frame && state.frame->width() == width && state.frame->height() == 6 / width &&
                  state.imagewidth == width && state.imageheight == 6 / width,
              "JPEG preserves oriented dimensions without upscaling");
        if (state.frame)
        {
            const auto bitmap = state.frame->GetBitmap();
            SelectedGdiObject selected(dc.get(), bitmap.bitmap());
            for (int j = 0; j < 6; ++j)
            {
                const int expected = 20 + 40 * (jpeg_samples::kOrder[orientation - 1][j] - '0');
                const auto pixel = GetPixel(dc.get(), j % width, j / width);
                Check(pixel != CLR_INVALID && std::abs(GetRValue(pixel) - expected) <= 8, "JPEG EXIF pixel order");
            }
        }
    }
    for (const auto space : {JCS_RGB, JCS_GRAYSCALE, JCS_CMYK, JCS_YCCK})
    {
        const bool cmyk = space == JCS_CMYK || space == JCS_YCCK;
        const auto icc = cmyk ? profile : jpeg_samples::LinearProfile(space == JCS_GRAYSCALE);
        WriteBytes(path, jpeg_samples::MakeJpeg(space, icc, space == JCS_CMYK));
        ImgJPEGItem item(path, 64, 64);
        item.Load();
        const auto state = item.GetDisplayState();
        Check(state.frame != nullptr, "JPEG with embedded ICC profile loads");
        if (state.frame)
        {
            const auto bitmap = state.frame->GetBitmap();
            SelectedGdiObject selected(dc.get(), bitmap.bitmap());
            const int top = GetRValue(GetPixel(dc.get(), 0, 0));
            const int bottom = GetRValue(GetPixel(dc.get(), 0, 1));
            Check(cmyk ? top >= 220 && bottom <= 65 && item.cmykprofilesource() == ImgItem::CmykProfileSource::Embedded
                       : std::abs(top - 188) <= 3, "JPEG color conversion reaches the display bitmap");
        }
    }
    WriteBytes(path, jpeg_samples::MakeJpeg(JCS_RGB, jpeg_samples::LinearProfile(true)));
    ImgJPEGItem mismatch(path, 64, 64);
    mismatch.Load();
    Check(!mismatch.GetDisplayState().frame, "RGB JPEG rejects a grayscale profile");

    // Some test executables have no bundled profile resource.
    if (ImgItem::LoadDefaultICCProfile().Succeeded())
    {
        WriteBytes(path, jpeg_samples::MakeJpeg(JCS_CMYK, {}));
        ImgJPEGItem untagged(path, 64, 64);
        untagged.Load();
        Check(untagged.GetDisplayState().frame &&
                  (untagged.cmykprofilesource() == ImgItem::CmykProfileSource::UserDefault ||
                   untagged.cmykprofilesource() == ImgItem::CmykProfileSource::BundledFallback),
              "Untagged CMYK JPEG uses the configured fallback");
    }
    WriteBytes(path, jpeg_samples::Oriented(6, true, 2051, 1025));
    ImgJPEGItem item(path, 100, 83);
    item.Load();
    const auto state = item.GetDisplayState();
    Check(state.frame && state.frame->width() == 41 && state.frame->height() == 83 &&
              state.imagewidth == 1025 && state.imageheight == 2051, "JPEG downscale uses original oriented aspect");
    DeleteFileW(path.c_str());
}

void TestJpegDecoderMetadataAndScaling()
{
    const auto jpeg = CreateJpeg(false, true);
    ImgJPEGDecoder decoder;

    Check(decoder.Initialize(jpeg.data(), jpeg.size()), "JPEG decoder reads generated image");
    Check(decoder.width() == 4 && decoder.height() == 2, "JPEG decoder reports source dimensions");
    Check(!decoder.is_cmyk(), "RGB JPEG is not reported as CMYK");
    Check(decoder.exif_data() != nullptr && decoder.exif_size() == 10, "JPEG decoder exposes EXIF marker");
    Check(decoder.icc_profile() == std::vector<unsigned char>({1, 2, 3, 4, 5, 6}),
          "JPEG decoder assembles ICC profile");
    Check(decoder.ConfigureOutput(1, 2, false), "JPEG decoder accepts scaled BGR output");
    Check(decoder.output_width() == 2 && decoder.output_height() == 1, "JPEG decoder calculates scaled dimensions");

    const auto stride = ((decoder.output_width() * 3) + 3) & ~3;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(stride) * decoder.output_height());
    Check(decoder.Decode(pixels.data(), stride, true), "JPEG decoder writes scaled bottom-up pixels");
}

void TestJpegDecoderCmyk()
{
    const auto jpeg = CreateJpeg(true, false);
    ImgJPEGDecoder decoder;

    Check(decoder.Initialize(jpeg.data(), jpeg.size()), "JPEG decoder reads generated CMYK image");
    Check(decoder.is_cmyk(), "CMYK JPEG is detected");
    Check(decoder.ConfigureOutput(1, 1, true), "JPEG decoder accepts CMYK output");

    const auto stride = ((decoder.output_width() * 4) + 3) & ~3;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(stride) * decoder.output_height());
    Check(decoder.Decode(pixels.data(), stride, true), "JPEG decoder writes CMYK pixels");
}

void TestJpegDecoderRejectsInvalidData()
{
    const unsigned char invalid[] = {1, 2, 3, 4};
    ImgJPEGDecoder decoder;

    Check(!decoder.Initialize(invalid, sizeof(invalid)), "JPEG decoder rejects invalid input");
    Check(!decoder.error().empty(), "JPEG decoder reports invalid-input error");
}

void TestJpegItemPreservesLoadError()
{
    const auto missing_path = TempPath(L"imgvw-missing-image.jpg");
    DeleteFileW(missing_path.c_str());

    ImgJPEGItem item(missing_path, 64, 64);
    item.Load();
    Check(item.status() == ImgItem::Status::Error && !item.errormessage().empty(),
          "JPEG item preserves a file-access failure for presentation");
}

void TestGdiBufferValidation()
{
    bool rejected = false;
    try
    {
        ImgItemHelper::GetBuffer(nullptr);
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    Check(rejected, "GDI buffer extraction rejects a null bitmap");

    rejected = false;
    try
    {
        ImgItemHelper::Get24bppRGBBitmap(0, 1, reinterpret_cast<PBYTE>(static_cast<UINT_PTR>(1)));
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    Check(rejected, "GDI bitmap creation rejects invalid dimensions before reading pixel data");
}

void TestJpegDecoderValidatesOutputBuffer()
{
    const auto jpeg = CreateJpeg(false, false);
    ImgJPEGDecoder decoder;

    Check(decoder.Initialize(jpeg.data(), jpeg.size()) && decoder.ConfigureOutput(1, 1, false),
          "JPEG decoder configures output for buffer validation");
    const auto short_stride = decoder.output_width() * 3 - 1;
    std::vector<unsigned char> pixels(static_cast<std::size_t>(short_stride) * decoder.output_height());
    Check(!decoder.Decode(pixels.data(), short_stride, true), "JPEG decoder rejects a short output stride");

    if ((std::numeric_limits<std::size_t>::max)() > (std::numeric_limits<unsigned long>::max)())
    {
        const auto oversized_size = static_cast<std::size_t>((std::numeric_limits<unsigned long>::max)()) + 1U;
        const auto* non_null_data = reinterpret_cast<const unsigned char*>(static_cast<UINT_PTR>(1));
        ImgJPEGDecoder oversized_input;
        Check(!oversized_input.Initialize(non_null_data, oversized_size),
              "JPEG decoder rejects input too large for libjpeg's size argument");
    }
}

void TestCmykProfileInstall()
{
    using Status = ImgItem::CmykProfileValidationStatus;
    const auto directory = TempPath(L"profile-test");
    const auto source = TempPath(L"profile.ICM");
    const auto destination = directory + L"\\default.icc";
    const auto black = jpeg_samples::BlackCmykProfile();
    WriteBytes(source, black);
    Check(ImgItem::InstallCMYKICCProfile(source, directory).Succeeded(), "install a valid ICM profile");
    const auto check_saved = [&] {
        FileMapView saved;
        Check(saved.TryOpen(destination, FileMapView::Mode::Read).Succeeded() &&
                  saved.filesize().LowPart == black.size() && std::memcmp(saved.data(), black.data(), black.size()) == 0,
              "installed profile retains the validated bytes");
    };
    check_saved();
    Check(ImgItem::InstallCMYKICCProfile(destination, directory).Succeeded(), "reselect the installed profile");

    auto link = black;
    if (link.size() >= 12)
    {
        std::memcpy(link.data() + 8, "link", 4);
        WriteBytes(source, link);
        Check(ImgItem::InstallCMYKICCProfile(source, directory).status == Status::InvalidProfile,
              "a CMYK device link cannot be used for conversion to sRGB");
    }
    WriteBytes(source, std::vector<unsigned char>(kMaxIccBytes + 1));
    Check(ImgItem::InstallCMYKICCProfile(source, directory).status == Status::FileSizeUnsupported,
          "profile size limit is shared with Linux");
    WriteBytes(source, jpeg_samples::LinearProfile(false));
    Check(ImgItem::InstallCMYKICCProfile(source, directory).status == Status::WrongColorSpace,
          "a rejected RGB profile leaves the installed CMYK profile intact");
    check_saved();
    WriteBytes(source, black);
    {
        FileMapView locked(destination, FileMapView::Mode::Read);
        Check(ImgItem::InstallCMYKICCProfile(source, directory).status == Status::StoreFailed,
              "failure to replace an in-use profile is reported");
    }
    check_saved();
    DeleteFileW(source.c_str());
    DeleteFileW(destination.c_str());
    Check(RemoveDirectoryW(directory.c_str()), "failed replacement leaves no temporary profile");
}

void TestBundledCmykProfile()
{
    ImgItem::UnloadDefaultICCProfile();
    const auto default_profile_load = ImgItem::LoadDefaultICCProfile();
    Check(default_profile_load.Succeeded() ||
              (default_profile_load.status == ImgItem::DefaultICCProfileLoadStatus::BundledResourceUnavailable &&
               default_profile_load.win32_error != ERROR_SUCCESS),
          "default CMYK profile loading reports either its source or a resource failure explicitly");

    const auto profile_path = GetFileAttributesW(L"resources/color/CGATS21_CRPC5.icc") != INVALID_FILE_ATTRIBUTES
                                  ? L"resources/color/CGATS21_CRPC5.icc"
                                  : L"../resources/color/CGATS21_CRPC5.icc";
    std::ifstream stream("resources/color/CGATS21_CRPC5.icc", std::ios::binary | std::ios::ate);
    if (!stream.is_open())
    {
        stream.open("../resources/color/CGATS21_CRPC5.icc", std::ios::binary | std::ios::ate);
    }

    Check(stream.is_open(), "bundled CMYK profile is present");
    if (!stream.is_open())
    {
        return;
    }

    const auto size = stream.tellg();
    Check(size == 3339888, "bundled CMYK profile has the validated size");
    if (size <= 0)
    {
        return;
    }

    stream.seekg(0);
    std::vector<unsigned char> profile_data(static_cast<std::size_t>(size));
    stream.read(reinterpret_cast<char*>(profile_data.data()), static_cast<std::streamsize>(size));
    Check(stream.good(), "bundled CMYK profile can be read");

    TestJpegDisplay(profile_data);
    const auto profile = cmsOpenProfileFromMem(profile_data.data(), static_cast<cmsUInt32Number>(profile_data.size()));
    Check(profile != nullptr, "Little CMS opens the bundled CMYK profile");
    if (profile == nullptr)
    {
        return;
    }

    Check(cmsGetColorSpace(profile) == cmsSigCmykData, "bundled profile uses the CMYK color space");
    const unsigned char expected_profile_id[] = {0xB0, 0xEB, 0x43, 0x15, 0x9B, 0xF2, 0x29, 0xC6,
                                                 0xEE, 0xDF, 0xAA, 0xAA, 0xA5, 0x4F, 0xF4, 0x97};
    unsigned char profile_id[sizeof(expected_profile_id)]{};
    cmsGetHeaderProfileID(profile, profile_id);
    Check(std::memcmp(profile_id, expected_profile_id, sizeof(profile_id)) == 0,
          "bundled profile has the validated ICC profile ID");

    auto color_profile =
        ColorProfile::OpenFromMemory(profile_data.data(), static_cast<cmsUInt32Number>(profile_data.size()));
    Check(color_profile.IsValid(), "ColorProfile opens the bundled CMYK profile");
    Check(color_profile.IsCmyk(), "ColorProfile validates the bundled CMYK color space");

    const auto validation = ImgItem::ValidateCMYKICCProfile(profile_path);
    Check(validation.status == ImgItem::CmykProfileValidationStatus::Valid && validation.Succeeded(),
          "CMYK profile validation reports a valid profile explicitly");

    const auto missing_profile_path = TempPath(L"imgvw-missing-profile.icc");
    DeleteFileW(missing_profile_path.c_str());
    const auto missing_validation = ImgItem::ValidateCMYKICCProfile(missing_profile_path);
    Check(missing_validation.status == ImgItem::CmykProfileValidationStatus::FileAccessFailed &&
              missing_validation.win32_error == ERROR_FILE_NOT_FOUND,
          "CMYK profile validation preserves file-access failures");

    const auto invalid_profile_path = TempPath(L"imgvw-invalid-profile.icc");
    WriteBytes(invalid_profile_path, {0x01, 0x02, 0x03, 0x04});
    const auto invalid_validation = ImgItem::ValidateCMYKICCProfile(invalid_profile_path);
    Check(invalid_validation.status == ImgItem::CmykProfileValidationStatus::InvalidProfile &&
              invalid_validation.win32_error == ERROR_SUCCESS,
          "CMYK profile validation distinguishes invalid profile data");
    DeleteFileW(invalid_profile_path.c_str());

    auto heap = GetProcessHeap();
    constexpr INT source_stride = 4;
    constexpr INT destination_stride = 4;
    auto transform_source = reinterpret_cast<PBYTE>(HeapAlloc(heap, 0, source_stride));
    Check(transform_source != nullptr, "CMYK transform test buffer is allocated");
    if (transform_source != nullptr)
    {
        transform_source[0] = 0;
        transform_source[1] = 0;
        transform_source[2] = 0;
        transform_source[3] = 0;
        const auto transform_result = ColorTransform::TransformCmyk8ReversedToBgr8(
            color_profile, 1, 1, source_stride, destination_stride, &transform_source, heap);
        Check(transform_result.Succeeded(), "ColorTransform converts reversed CMYK to BGR");
        Check(ColorTransform::TransformCmyk8ReversedToBgr8(color_profile, 1, 1, 3, destination_stride,
                                                           &transform_source, heap)
                      .status == ColorTransformStatus::InvalidInput,
              "ColorTransform rejects a short CMYK source stride");
        Check(
            ColorTransform::TransformCmyk8ReversedToBgr8(color_profile, 1, 1, source_stride, 2, &transform_source, heap)
                    .status == ColorTransformStatus::InvalidInput,
            "ColorTransform rejects a short BGR destination stride");
        Check(ColorTransform::TransformCmyk8ReversedToBgr8(color_profile, 1, (std::numeric_limits<INT>::max)(),
                                                           source_stride, destination_stride, &transform_source, heap)
                      .status == ColorTransformStatus::InvalidInput,
              "ColorTransform rejects a transformed buffer beyond the Win32 display limit");
        HeapFree(heap, 0, transform_source);
    }

    const auto srgb_profile = cmsCreate_sRGBProfile();
    Check(srgb_profile != nullptr, "Little CMS creates an sRGB profile for validation");
    if (srgb_profile != nullptr)
    {
        cmsUInt32Number srgb_size{};
        Check(cmsSaveProfileToMem(srgb_profile, nullptr, &srgb_size) != FALSE && srgb_size > 0,
              "Little CMS reports the serialized sRGB profile size");
        std::vector<unsigned char> srgb_data(srgb_size);
        Check(cmsSaveProfileToMem(srgb_profile, srgb_data.data(), &srgb_size) != FALSE,
              "Little CMS serializes an sRGB profile");
        const auto srgb_profile_path = TempPath(L"imgvw-srgb-profile.icc");
        WriteBytes(srgb_profile_path, srgb_data);
        const auto srgb_validation = ImgItem::ValidateCMYKICCProfile(srgb_profile_path);
        Check(srgb_validation.status == ImgItem::CmykProfileValidationStatus::WrongColorSpace,
              "CMYK profile validation distinguishes a non-CMYK profile");
        DeleteFileW(srgb_profile_path.c_str());
    }

    const auto transform = cmsCreateTransform(profile, TYPE_CMYK_8_REV, srgb_profile, TYPE_BGR_8, INTENT_PERCEPTUAL, 0);
    Check(transform != nullptr, "bundled profile creates the required CMYK-to-BGR transform");

    if (transform != nullptr)
    {
        cmsDeleteTransform(transform);
    }
    if (srgb_profile != nullptr)
    {
        cmsCloseProfile(srgb_profile);
    }
    cmsCloseProfile(profile);
}
} // namespace

void RunImageTests()
{
    TestImgCacheKeyUsesViewport();
    TestImgItemLoadCompletionResults();
    TestGdiItemPreservesTopRowOrientation();
    Check(RunPngDecoderTests() == 0, "Shared PNG decoder tests pass");
    TestPngDisplay();
    TestHeifDisplay();
    TestJpegDecoderMetadataAndScaling();
    TestJpegDecoderCmyk();
    TestJpegDecoderRejectsInvalidData();
    TestJpegItemPreservesLoadError();
    TestGdiBufferValidation();
    TestJpegDecoderValidatesOutputBuffer();
    TestCmykProfileInstall();
    TestBundledCmykProfile();
}
