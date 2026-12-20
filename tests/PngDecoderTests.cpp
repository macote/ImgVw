#include "PngDecoder.h"

#include <png.h>

int main()
{
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = 1;
    image.height = 2;
    image.format = PNG_FORMAT_RGBA;
    const ImageFrame::PixelBuffer pixels{255, 0, 0, 255, 0, 0, 255, 128};
    unsigned char encoded[1024]{};
    png_alloc_size_t size = sizeof(encoded);
    if (!png_image_write_to_memory(&image, encoded, &size, 0, pixels.data(), 0, nullptr))
    {
        return 1;
    }

    const auto frame = DecodePng(encoded, size);
    if (!frame || frame->width() != 1 || frame->height() != 2 || frame->stride() != 4 ||
        frame->format() != PixelFormat::Rgba8 || frame->row_order() != RowOrder::TopDown || *frame->pixels() != pixels)
    {
        return 1;
    }
    return DecodePng(nullptr, 0) || DecodePng(encoded, size / 2) || DecodePng(pixels.data(), pixels.size());
}
