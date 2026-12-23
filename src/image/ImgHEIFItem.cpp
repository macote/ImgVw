#include "ImgHEIFItem.h"

#include "HeifDecoder.h"
#include "ImgRgbaBitmap.h"

#include <utility>

namespace
{
std::wstring Utf8ToWide(const char* text)
{
    if (text == nullptr || text[0] == '\0')
    {
        return {};
    }

    const auto length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1)
    {
        return {};
    }

    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, &result[0], length);
    result.resize(static_cast<std::size_t>(length - 1));
    return result;
}

void ReportProgress(int percent, void* context)
{
    static_cast<ImgItem*>(context)->SetLoadingProgressPercent(percent);
}
} // namespace

ImgHEIFItem::ImgHEIFItem(std::wstring filepath, INT targetwidth, INT targetheight)
    : ImgItem(std::move(filepath), targetwidth, targetheight)
{
    SetSupportsLoadingProgress(TRUE);
}

void ImgHEIFItem::Load()
{
    SetStatus(Status::Loading);
    ResetLoadingProgress();
    const LoadCompletion completion(*this);

    try
    {
        FileMapView file_map(filepath_, FileMapView::Mode::Read);
        if (!CheckImageSource(file_map))
        {
            return;
        }
        if (file_map.filesize().HighPart != 0 || file_map.filesize().LowPart == 0)
        {
            SetError(L"HEIF file is empty or too large.");
            return;
        }

        const auto frame = DecodeHeif(file_map.data(), file_map.filesize().LowPart, {targetwidth_, targetheight_},
                                      ReportProgress, this);
        if (!frame)
        {
            SetError(Utf8ToWide(frame.Error().message.c_str()), frame.Error().code);
            return;
        }
        SetImageDimensions(frame->source_width(), frame->source_height());
        if (frame->width() > targetwidth_ || frame->height() > targetheight_)
        {
            SetError(L"Scaling HEIF primary image failed.");
            return;
        }
        WriteRgbaBitmap(*frame, pending_displaybuffer_);
        SetupDisplayParameters(TRUE);
    }
    catch (const FileMapError& error)
    {
        SetFileError(error);
    }
    catch (const std::exception& error)
    {
        SetError(Utf8ToWide(error.what()));
    }
    catch (...)
    {
        SetError(L"Unexpected HEIF loading failure.");
    }
}
