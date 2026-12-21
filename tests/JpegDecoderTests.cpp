#include "ImageDecoder.h"

#include <cstdio>
#include <cstdlib>
#include <jpeglib.h>

namespace
{
ImageFrame::PixelBuffer MakeJpeg(unsigned char orientation)
{
    jpeg_compress_struct encoder{};
    jpeg_error_mgr errors{};
    encoder.err = jpeg_std_error(&errors);
    jpeg_create_compress(&encoder);
    unsigned char* data = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&encoder, &data, &size);
    encoder.image_width = 3;
    encoder.image_height = 2;
    encoder.input_components = 1;
    encoder.in_color_space = JCS_GRAYSCALE;
    jpeg_set_defaults(&encoder);
    jpeg_set_quality(&encoder, 100, TRUE);
    jpeg_start_compress(&encoder, TRUE);
    const unsigned char exif[] = {'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0,
                                  0x12, 1, 3, 0, 1, 0, 0, 0, orientation, 0, 0, 0, 0, 0, 0, 0};
    jpeg_write_marker(&encoder, JPEG_APP0 + 1, exif, sizeof(exif));
    unsigned char samples[] = {20, 60, 100, 140, 180, 220};
    JSAMPROW rows[] = {samples, samples + 3};
    jpeg_write_scanlines(&encoder, rows, 2);
    jpeg_finish_compress(&encoder);
    ImageFrame::PixelBuffer result(data, data + size);
    jpeg_destroy_compress(&encoder);
    std::free(data);
    return result;
}
} // namespace

int main()
{
    const char* expected[] = {"012345", "210543", "543210", "345012", "031425", "304152", "524130", "251403"};
    for (int orientation = 1; orientation <= 8; ++orientation)
    {
        const auto data = MakeJpeg(orientation);
        const auto frame = DecodeImage(data.data(), data.size());
        if (!frame || frame->format() != PixelFormat::Bgr8 || frame->width() != (orientation < 5 ? 3 : 2) ||
            frame->height() != (orientation < 5 ? 2 : 3) || frame->pixels()->size() != 18)
        {
            return 1;
        }
        for (int i = 0; i < 6; ++i)
        {
            const int sample = 20 + 40 * (expected[orientation - 1][i] - '0');
            if (std::abs((*frame->pixels())[3 * i] - sample) > 8)
            {
                std::fprintf(stderr, "Incorrect JPEG orientation %d at pixel %d\n", orientation, i);
                return 1;
            }
        }
    }
    const unsigned char invalid[] = {0xff, 0xd8, 0xff, 0xd9};
    const auto failed = DecodeImage(invalid, sizeof(invalid));
    const auto empty = DecodeImage(nullptr, 0);
    return failed || failed.Error().code != ErrorCode::DecodeFailed || empty ||
           empty.Error().code != ErrorCode::InvalidArgument;
}
