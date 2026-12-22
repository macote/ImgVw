#include "ImageDecoder.h"

#include <glib.h>
#include <iostream>

int main()
{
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
