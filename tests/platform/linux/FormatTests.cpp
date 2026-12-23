#include "ImageDecoder.h"
#include "../../support/RasterSamples.h"

#include <glib.h>

#include <fstream>
#include <iostream>
#include <iterator>

bool Matches(const unsigned char* p, SamplePixel expected)
{
    return p[3] == expected.alpha &&
           (!expected.alpha || (p[0] == expected.red && p[1] == expected.green && p[2] == expected.blue));
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }
    for (const auto& sample : kRasterSamples)
    {
        std::ifstream input(std::string(argv[1]) + "/" + sample.name, std::ios::binary);
        const std::vector<unsigned char> data(std::istreambuf_iterator<char>{input}, {});
        const auto frame = DecodeImage(data.data(), data.size());
        const auto fitted = DecodeImage(data.data(), data.size(), nullptr, {1, 1});
        if (!frame || frame->width() != sample.width || frame->height() != sample.height ||
            !Matches(frame->pixels()->data(), sample.first) ||
            !Matches(frame->pixels()->data() + frame->pixels()->size() - 4, sample.last) ||
            !fitted || fitted->width() != 1 || fitted->height() != 1 || fitted->source_width() != sample.width ||
            fitted->source_height() != sample.height || DecodeImage(data.data(), 6))
        {
            std::cerr << "Unexpected raster result for " << sample.name << '\n';
            return 1;
        }
    }

    const unsigned char movie[] = {0, 0, 0, 20, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm',
                                   0, 0, 0, 0, 'm', 'p', '4', '2'};
    const auto unsupported = DecodeImage(movie, sizeof(movie));
    if (unsupported || unsupported.Error().code != ErrorCode::UnsupportedFormat)
    {
        std::cerr << "A generic MP4 must not be routed to the HEIF decoder.\n";
        return 1;
    }

    // Each sample encodes one opaque red pixel.
    const char* samples[] = {
        // BMP
        "Qk06AAAAAAAAADYAAAAoAAAAAQAAAAEAAAABABgAAAAAAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAD/AA==",
        // ICO
        "AAABAAEAAQEAAAEAIAAwAAAAFgAAACgAAAABAAAAAgAAAAEAIAAAAAAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAP//AAAAAA==",
        // GIF
        "R0lGODlhAQABAIAAAP8AAAAAACwAAAAAAQABAAACAkQBADs=",
        // TIFF
        "SUkqAAgAAAAKAAABBAABAAAAAQAAAAEBBAABAAAAAQAAAAIBAwADAAAAhgAAAAMBAwABAAAAAQAAAAYBAwABAAAAAgAAABEB"
        "BAABAAAAjAAAABUBAwABAAAAAwAAABYBBAABAAAAAQAAABcBBAABAAAAAwAAABwBAwABAAAAAQAAAAAAAAAIAAgACAD/AAA=",
    };
    for (const auto* sample : samples)
    {
        gsize size{};
        g_autofree auto* data = g_base64_decode(sample, &size);
        auto frame = DecodeImage(data, size);
        if (!frame || frame->width() != 1 || frame->height() != 1 ||
            *frame->pixels() != ImageFrame::PixelBuffer{255, 0, 0, 255} || DecodeImage(data, 6))
        {
            std::cerr << "Unexpected decode for " << sample << '\n';
            return 1;
        }
    }
}
