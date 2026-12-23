#include "ImgJPEGItem.h"
#include "JpegFrame.h"

#include <cstring>
#include <string>
#include <utility>

namespace
{
constexpr DWORD kProgressFileSizeThresholdBytes = 100ul * 1024ul * 1024ul;

std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty())
    {
        return L"JPEG loading failed.";
    }

    const auto length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
    {
        return L"JPEG loading failed.";
    }

    std::wstring wide_text(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide_text[0], length) == 0)
    {
        return L"JPEG loading failed.";
    }

    return wide_text;
}
} // namespace

ImgJPEGItem::ImgJPEGItem(std::wstring filepath, INT targetwidth, INT targetheight)
    : ImgItem(std::move(filepath), targetwidth, targetheight)
{
    SetSupportsLoadingProgress(TRUE);
}

void ImgJPEGItem::UpdateDecodeProgress(int percent, void* context)
{
    auto item = reinterpret_cast<ImgJPEGItem*>(context);
    if (item != nullptr)
    {
        item->SetLoadingProgressPercent(percent);
    }
}

void ImgJPEGItem::SetLoadError()
{
    SetError(Utf8ToWide(errorstring_));
}

void ImgJPEGItem::Load()
{
    SetStatus(Status::Loading);
    ResetLoadingProgress();

    const LoadCompletion completion(*this);
    try
    {
        FileMapView jpegfilemap(filepath_, FileMapView::Mode::Read);
        if (!CheckImageSource(jpegfilemap))
        {
            return;
        }
        if (jpegfilemap.filesize().HighPart > 0)
        {
            errorstring_ = "JPEG file exceeds the supported size.";
            SetLoadError();
            return;
        }

        const auto showprogress = jpegfilemap.filesize().LowPart >= kProgressFileSizeThresholdBytes;
        if (showprogress)
        {
            SetLoadingProgressPercent(0);
        }

        ImgJPEGDecoder decoder;
        if (!decoder.Initialize(jpegfilemap.data(), jpegfilemap.filesize().LowPart))
        {
            errorstring_ = decoder.error();
            SetLoadError();
            return;
        }

        width_ = decoder.width();
        height_ = decoder.height();
        const auto frame = DecodeJpegFrame(decoder, {targetwidth_, targetheight_},
                                           [this] { return CreateDefaultCmykTransform(); },
                                           showprogress ? UpdateDecodeProgress : nullptr, this);
        if (!frame)
        {
            errorstring_ = decoder.error().empty() ? "JPEG dimensions or color profile unsupported." : decoder.error();
            SetLoadError();
            return;
        }
        if (decoder.is_cmyk() && cmykprofilesource() == CmykProfileSource::None)
        {
            SetEmbeddedCmykProfile();
        }
        SetImageDimensions(frame->source_width(), frame->source_height());

        // Win32 DIB rows must be DWORD-aligned.
        const int stride = (frame->width() * 3 + 3) & ~3;
        const auto* data = frame->pixels()->data();
        ImageFrame::PixelBuffer padded;
        if (static_cast<std::size_t>(stride) != frame->stride())
        {
            padded.resize(static_cast<std::size_t>(stride) * frame->height());
            for (int y = 0; y < frame->height(); ++y)
            {
                std::memcpy(padded.data() + static_cast<std::size_t>(y) * stride, data + y * frame->stride(),
                            frame->stride());
            }
            data = padded.data();
        }
        pending_displaybuffer_.WriteData(frame->width(), frame->height(), stride, data);
        SetupDisplayParameters(TRUE);
    }
    catch (const FileMapError& error)
    {
        SetFileError(error);
    }
    catch (const std::exception& error)
    {
        errorstring_ = error.what();
        SetLoadError();
    }
    catch (...)
    {
        errorstring_ = "Unexpected JPEG loading failure.";
        SetLoadError();
    }
}
