#include "AppCommand.h"
#include "AppError.h"
#include "ExifOrientation.h"
#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgFileList.h"
#include "ImgResampler.h"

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

void TestPortableContracts()
{
    const AppError error{ErrorDomain::Decoder, 7, "decode failed"};
    Check(error.domain == ErrorDomain::Decoder && error.code == 7, "portable errors preserve domain and code");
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
    files.Add(L"b.jpg");
    files.Add(L"a.jpg");
    files.Add(L"c.jpg");
    Check(files.CurrentPath() == L"a.jpg", "navigation uses stable ordering");

    std::set<std::wstring> visited;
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
    TestResampler();

    if (failures != 0)
    {
        std::cerr << failures << " portable core assertion(s) failed.\n";
        return 1;
    }

    std::cout << "All portable core tests passed.\n";
    return 0;
}
