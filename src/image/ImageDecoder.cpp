#include "ImageDecoder.h"

#include "HeifDecoder.h"
#include "IconDecoder.h"
#include "ImageSignature.h"
#include "JpegFrame.h"
#include "PngDecoder.h"
#include "RasterFormat.h"
#include "RgbaFrame.h"
#include "TiffDecoder.h"

#ifdef __linux__
#include <gdk-pixbuf/gdk-pixbuf.h>
#endif

#include <cstdint>
#include <cstring>

namespace
{
#ifdef __linux__
std::optional<ImageFrame> DecodePixbuf(const void* data, std::size_t size)
{
    if (size > G_MAXSSIZE)
    {
        return std::nullopt;
    }
    g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_data(data, size, nullptr);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_new_from_stream(stream, nullptr, nullptr);
    if (!image)
    {
        return std::nullopt;
    }
    const int width = gdk_pixbuf_get_width(image);
    const int height = gdk_pixbuf_get_height(image);
    if (width <= 0 || height <= 0 || width > (64 * 1024 * 1024) / height)
    {
        return std::nullopt;
    }

    const auto stride = static_cast<std::size_t>(width) * 4;
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    const auto* source = gdk_pixbuf_read_pixels(image);
    const auto pitch = static_cast<std::size_t>(gdk_pixbuf_get_rowstride(image));
    const bool alpha = gdk_pixbuf_get_has_alpha(image);
    for (int y = 0; y < height; ++y)
    {
        auto* row = pixels->data() + y * stride;
        const auto* input = source + y * pitch;
        if (alpha)
        {
            std::memcpy(row, input, stride);
            continue;
        }
        for (int x = 0; x < width; ++x)
        {
            std::memcpy(row + 4 * x, input + 3 * x, 3);
            row[4 * x + 3] = 255;
        }
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
#endif

} // namespace

Result<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback, ImageSize target)
{
    if (!data || !size)
    {
        return Result<ImageFrame>::Failure({ErrorDomain::Decoder, ErrorCode::InvalidArgument, 0, "No image data."});
    }

    const auto* bytes = static_cast<const unsigned char*>(data);
    std::optional<ImageFrame> frame;
    switch (DetectImageFormat(bytes, size))
    {
    case DetectedImageFormat::Unknown:
        return Result<ImageFrame>::Failure(
            {ErrorDomain::Decoder, ErrorCode::UnsupportedFormat, 0, "Unrecognized or unsupported image format."});
    case DetectedImageFormat::HEIF:
    {
        auto heif = DecodeHeif(data, size, target);
        if (heif)
        {
            return heif;
        }
        auto error = heif.Error();
        error.message = error.code == ErrorCode::UnsupportedFormat ? "No decoder is available for this HEIF image."
                                                                    : "The image is damaged or too large to open.";
        return Result<ImageFrame>::Failure(std::move(error));
    }
    case DetectedImageFormat::JPEG:
    {
        ImgJPEGDecoder decoder;
        if (decoder.Initialize(bytes, size))
        {
            frame = DecodeJpegFrame(decoder, target, fallback);
        }
        break;
    }
    case DetectedImageFormat::PNG:
        frame = FitRgbaFrame(DecodePng(data, size), target);
        break;
    case DetectedImageFormat::TIFF:
        frame = FitRgbaFrame(DecodeTiff(bytes, size), target);
        break;
    case DetectedImageFormat::ICO:
        frame = FitRgbaFrame(DecodeIcon(bytes, size), target);
        break;
    case DetectedImageFormat::BMP:
    case DetectedImageFormat::GIF:
#ifdef __linux__
        if (ValidRasterHeader(DetectRasterFormat(bytes, size), bytes, size))
        {
            frame = FitRgbaFrame(DecodePixbuf(data, size), target);
        }
#endif
        break;
    }
    if (!frame)
    {
        return Result<ImageFrame>::Failure(
            {ErrorDomain::Decoder, ErrorCode::DecodeFailed, 0, "The image is damaged or too large to open."});
    }
    return Result<ImageFrame>::Success(std::move(*frame));
}
