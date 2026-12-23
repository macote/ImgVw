#include "ImgPNGItem.h"

#include "ImgRgbaBitmap.h"
#include "PngDecoder.h"
#include "RgbaFrame.h"

void ImgPNGItem::Load()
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
        if (file.filesize().HighPart != 0)
        {
            SetError(L"PNG file exceeds the supported size.");
        }
        else if (auto frame = FitRgbaFrame(DecodePng(file.data(), file.filesize().LowPart),
                                           {targetwidth_, targetheight_}))
        {
            SetImageDimensions(frame->source_width(), frame->source_height());
            // GTK can scale an unfitted frame at presentation time. A Win32 DIB would be clipped.
            if (frame->width() > targetwidth_ || frame->height() > targetheight_)
            {
                SetError(L"PNG exceeds the supported resize limits.");
            }
            else
            {
                WriteRgbaBitmap(*frame, pending_displaybuffer_);
                SetupDisplayParameters(TRUE);
            }
        }
        else
        {
            SetError(L"Invalid or oversized PNG image.");
        }
    }
    catch (const FileMapError& error)
    {
        SetFileError(error);
    }
    catch (const std::exception&)
    {
        SetError(L"Could not load the PNG image.");
    }
}
