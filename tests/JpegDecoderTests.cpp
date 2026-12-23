#include "ImageDecoder.h"
#include "support/JpegSamples.h"

int main()
{
    for (int variant = 0; variant < 16; ++variant)
    {
        const int orientation = variant % 8 + 1;
        const auto data = jpeg_samples::Oriented(orientation, variant >= 8);
        const auto frame = DecodeImage(data.data(), data.size());
        if (!frame || frame->format() != PixelFormat::Bgr8 || frame->width() != (orientation < 5 ? 3 : 2) ||
            frame->height() != (orientation < 5 ? 2 : 3) || frame->pixels()->size() != 18)
        {
            return 1;
        }
        for (int i = 0; i < 6; ++i)
        {
            const int sample = 20 + 40 * (jpeg_samples::kOrder[orientation - 1][i] - '0');
            if (std::abs((*frame->pixels())[3 * i] - sample) > 8)
            {
                std::fprintf(stderr, "Incorrect JPEG orientation %d at pixel %d\n", orientation, i);
                return 1;
            }
        }
    }
    const auto large = jpeg_samples::Oriented(6, true, 2051, 1025);
    const auto scaled = DecodeImage(large.data(), large.size(), nullptr, {100, 83});
    if (!scaled || scaled->width() != 41 || scaled->height() != 83 ||
        scaled->source_width() != 1025 || scaled->source_height() != 2051)
    {
        return 1;
    }
    const unsigned char invalid[] = {0xff, 0xd8, 0xff, 0xd9};
    const auto failed = DecodeImage(invalid, sizeof(invalid));
    const auto empty = DecodeImage(nullptr, 0);
    return failed || failed.Error().code != ErrorCode::DecodeFailed || empty ||
           empty.Error().code != ErrorCode::InvalidArgument;
}
