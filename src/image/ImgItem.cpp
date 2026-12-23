#include "ImgItem.h"
#include "ImageSignature.h"

ImgItem::ImgItem(std::wstring filepath, INT targetwidth, INT targetheight)
    : ImgItem(std::move(filepath), targetwidth, targetheight, CreateEventW, SetEvent, ResetEvent, 0)
{
}

#if defined(IMGVW_TESTING)
ImgItem::ImgItem(std::wstring filepath, INT targetwidth, INT targetheight, LoadedEventCreate createevent,
                 LoadedEventSignal signalevent, LoadedEventReset resetevent)
    : ImgItem(std::move(filepath), targetwidth, targetheight, createevent, signalevent, resetevent, 0)
{
}
#endif

ImgItem::ImgItem(std::wstring filepath, INT targetwidth, INT targetheight, LoadedEventCreate createevent,
                 LoadedEventSignal signalevent, LoadedEventReset resetevent, int)
    : filepath_(std::move(filepath)), targetwidth_(targetwidth), targetheight_(targetheight),
      loadedevent_((createevent == nullptr ? CreateEventW : createevent)(nullptr, TRUE, FALSE, nullptr)),
      loadedeventcreationerror_(loadedevent_.valid() ? ERROR_SUCCESS : GetLastError()),
      signalloadedevent_(signalevent == nullptr ? SetEvent : signalevent),
      resetloadedevent_(resetevent == nullptr ? ResetEvent : resetevent)
{
    heap_ = GetProcessHeap();
    if (!loadedevent_.valid())
    {
        loadcompletionresult_ = {LoadCompletionStatus::EventCreationFailed, loadedeventcreationerror_};
    }
}

ImgItem::DisplayFrame::DisplayFrame(ImgBuffer buffer, INT targetwidth, INT targetheight, BOOL topdownbitmap)
    : buffer_(std::move(buffer))
{
    bitmapinfo_.bmiHeader.biCompression = BI_RGB;
    bitmapinfo_.bmiHeader.biBitCount = 24;
    bitmapinfo_.bmiHeader.biWidth = buffer_.width();
    bitmapinfo_.bmiHeader.biHeight = topdownbitmap ? -buffer_.height() : buffer_.height();
    bitmapinfo_.bmiHeader.biPlanes = 1;
    bitmapinfo_.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    offsetx_ = (targetwidth - buffer_.width()) / 2;
    offsety_ = (targetheight - buffer_.height()) / 2;
}

ImgBitmap ImgItem::DisplayFrame::GetBitmap() const
{
    const auto filemap = buffer_.GetFileMapView();
    return ImgBitmap(&bitmapinfo_, filemap.data(), buffer_.buffersize());
}

void ImgItem::Unload()
{
    {
        CriticalSectionLock lock(displaystatecriticalsection_);
        status_ = Status::Queued;
        displayframe_.reset();
        errormessage_.clear();
        error_ = ErrorCode::None;
        identity_.reset();
        imagewidth_ = 0;
        imageheight_ = 0;
        hasfilesize_ = FALSE;
        filesize_ = 0;
    }
    ResetLoadingProgress();
    iccprofileloadfailed_ = FALSE;
    cmykprofilesource_ = CmykProfileSource::None;
    ResetLoadCompletion();
}

ImgItem::LoadCompletionResult ImgItem::loadcompletionresult() const
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    return loadcompletionresult_;
}

bool ImgItem::SignalLoadComplete()
{
    if (!loadedevent_.valid())
    {
        return false;
    }

    {
        CriticalSectionLock lock(displaystatecriticalsection_);
        loadcompletionresult_ = {LoadCompletionStatus::Signaled, ERROR_SUCCESS};
    }
    if (!signalloadedevent_(loadedevent_.get()))
    {
        const auto error = GetLastError();
        CriticalSectionLock lock(displaystatecriticalsection_);
        loadcompletionresult_ = {LoadCompletionStatus::SignalFailed, error};
        return false;
    }

    return true;
}

bool ImgItem::ResetLoadCompletion()
{
    if (!loadedevent_.valid())
    {
        return false;
    }
    if (!resetloadedevent_(loadedevent_.get()))
    {
        const auto error = GetLastError();
        CriticalSectionLock lock(displaystatecriticalsection_);
        loadcompletionresult_ = {LoadCompletionStatus::ResetFailed, error};
        return false;
    }

    CriticalSectionLock lock(displaystatecriticalsection_);
    loadcompletionresult_ = {LoadCompletionStatus::Pending, ERROR_SUCCESS};
    return true;
}

void ImgItem::SetupDisplayParameters(BOOL topdownbitmap)
{
    auto frame = std::make_shared<const DisplayFrame>(std::move(pending_displaybuffer_), targetwidth_, targetheight_,
                                                      topdownbitmap);
    CriticalSectionLock lock(displaystatecriticalsection_);
    displayframe_ = std::move(frame);
    errormessage_.clear();
    error_ = ErrorCode::None;
    status_ = Status::Ready;
}

void ImgItem::SetStatus(Status status)
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    status_ = status;
    if (status != Status::Ready)
    {
        displayframe_.reset();
    }
    if (status == Status::Loading)
    {
        errormessage_.clear();
        error_ = ErrorCode::None;
        identity_.reset();
        imagewidth_ = 0;
        imageheight_ = 0;
        hasfilesize_ = FALSE;
        filesize_ = 0;
    }
}

bool ImgItem::CheckImageSource(const FileMapView& file)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.FileInformation(info))
    {
        CriticalSectionLock lock(displaystatecriticalsection_);
        identity_ = info;
    }
    const auto size = static_cast<ULONGLONG>(file.filesize().QuadPart);
    SetFileSize(size);
    // Recheck the mapped data. A suffix fallback or a file changed since the probe may not be an image.
    if (DetectImageFormat(file.data(), static_cast<std::size_t>((std::min<ULONGLONG>)(size, kImageProbeBytes))) ==
        DetectedImageFormat::Unknown)
    {
        SetError(L"Unrecognized or unsupported image format.", ErrorCode::UnsupportedFormat);
        return false;
    }
    return true;
}

void ImgItem::SetFileError(const FileMapError& error)
{
    if (error.status() == FileMapStatus::MappingFailed && error.win32_error() == ERROR_FILE_INVALID)
    {
        SetFileSize(0);
        SetError(L"No image data.", ErrorCode::InvalidArgument);
        return;
    }
    SetError(L"Could not read the file (Windows error " + std::to_wstring(error.win32_error()) + L").",
             ErrorCode::IoFailure);
}

void ImgItem::SetError(std::wstring errormessage, ErrorCode error)
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    displayframe_.reset();
    errormessage_ = std::move(errormessage);
    error_ = error;
    status_ = Status::Error;
}

void ImgItem::SetImageDimensions(INT width, INT height)
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    imagewidth_ = width;
    imageheight_ = height;
}

void ImgItem::SetFileSize(ULONGLONG filesize)
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    hasfilesize_ = TRUE;
    filesize_ = filesize;
}

ImgItem::DisplayState ImgItem::GetDisplayState() const
{
    CriticalSectionLock lock(displaystatecriticalsection_);
    return DisplayState{status_, displayframe_, errormessage_, imagewidth_, imageheight_, hasfilesize_, filesize_,
                        error_, identity_};
}

ImgBitmap ImgItem::GetDisplayBitmap() const
{
    const auto state = GetDisplayState();
    if (state.status != Status::Ready || state.frame == nullptr)
    {
        throw std::runtime_error("ImgItem.GetDisplayBitmap() called without a ready display frame.");
    }

    return state.frame->GetBitmap();
}
