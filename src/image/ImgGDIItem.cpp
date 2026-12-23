#include "ImgGDIItem.h"

#include "IconDecoder.h"
#include "ImgRgbaBitmap.h"
#include "RasterFormat.h"
#include "RgbaFrame.h"
#include "TiffDecoder.h"

#include <limits>

namespace
{
std::optional<ImageFrame> DecodeGdiFrame(const std::wstring& path, Gdiplus::Status& status)
{
    Gdiplus::Bitmap bitmap(path.c_str(), FALSE);
    status = bitmap.GetLastStatus();
    if (status != Gdiplus::Ok)
    {
        return std::nullopt;
    }
    const auto width = bitmap.GetWidth();
    const auto height = bitmap.GetHeight();
    if (!width || !height || width > (64U * 1024 * 1024) / height)
    {
        return std::nullopt;
    }

    // The default active frame is the first GIF frame. Request straight alpha before resizing.
    const Gdiplus::Rect rect(0, 0, width, height);
    const std::size_t stride = width * 4;
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    Gdiplus::BitmapData bits{};
    status = bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bits);
    if (status != Gdiplus::Ok)
    {
        return std::nullopt;
    }
    const auto pitch = static_cast<std::int64_t>(bits.Stride);
    const auto absolute = static_cast<std::size_t>(pitch < 0 ? -pitch : pitch);
    if (!bits.Scan0 || absolute < stride || bits.Width != width || bits.Height != height ||
        absolute > static_cast<std::size_t>((std::numeric_limits<std::ptrdiff_t>::max)()) / height)
    {
        bitmap.UnlockBits(&bits);
        return std::nullopt;
    }
    for (unsigned y = 0; y < height; ++y)
    {
        const auto* src = static_cast<const BYTE*>(bits.Scan0) + y * pitch;
        auto* dest = pixels->data() + y * stride;
        for (unsigned x = 0; x < width; ++x, src += 4, dest += 4)
        {
            dest[0] = src[2];
            dest[1] = src[1];
            dest[2] = src[0];
            dest[3] = src[3];
        }
    }
    status = bitmap.UnlockBits(&bits);
    if (status != Gdiplus::Ok)
    {
        return std::nullopt;
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
} // namespace

void ImgGDIItem::Load()
{
    SetStatus(Status::Loading);
    const LoadCompletion completion(*this);
    try
    {
        FileMapView file(filepath_, FileMapView::Mode::Read);
        if (!CheckImageSource(file))
        {
            return;
        }
        if (static_cast<ULONGLONG>(file.filesize().QuadPart) > (std::numeric_limits<std::size_t>::max)())
        {
            SetError();
            return;
        }
        const auto size = static_cast<std::size_t>(file.filesize().QuadPart);
        const auto* data = file.data();
        std::optional<ImageFrame> frame;
        const auto format = DetectRasterFormat(data, size);
        if (!ValidRasterHeader(format, data, size))
        {
            SetError();
            return;
        }
        switch (format)
        {
        case RasterFormat::Tiff:
            frame = DecodeTiff(data, size);
            break;
        case RasterFormat::Icon:
            frame = DecodeIcon(data, size);
            break;
        case RasterFormat::Unknown:
            SetError(L"Unrecognized or unsupported image format.", ErrorCode::UnsupportedFormat);
            return;
        case RasterFormat::Bmp:
        case RasterFormat::Gif:
            frame = DecodeGdiFrame(filepath_, lastgdiplusstatus_);
            break;
        }
        frame = FitRgbaFrame(std::move(frame), {targetwidth_, targetheight_});
        if (!frame || frame->width() > targetwidth_ || frame->height() > targetheight_)
        {
            SetError();
            return;
        }
        SetImageDimensions(frame->source_width(), frame->source_height());
        WriteRgbaBitmap(*frame, pending_displaybuffer_);
        SetupDisplayParameters(TRUE);
    }
    catch (const FileMapError& error)
    {
        SetFileError(error);
    }
    catch (const std::exception&)
    {
        SetError();
    }
}

void ImgGDIItem::Unload()
{
    lastgdiplusstatus_ = Gdiplus::Status::Ok;
    ImgItem::Unload();
}
