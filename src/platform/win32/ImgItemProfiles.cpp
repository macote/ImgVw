#include "ImgItem.h"
#include "resource.h"

ColorProfile ImgItem::DefaultICCProfile;

ImgItem::CmykProfileSource ImgItem::DefaultICCProfileSource = ImgItem::CmykProfileSource::None;

CriticalSection ImgItem::DefaultICCProfileCriticalSection;

namespace
{
ImgItem::CmykProfileValidationResult OpenCmykProfile(const std::wstring& path, FileMapView& file, ColorProfile& profile)
{
    using Status = ImgItem::CmykProfileValidationStatus;
    const auto result = file.TryOpen(path, FileMapView::Mode::Read);
    if (!result.Succeeded())
    {
        return {Status::FileAccessFailed, result.win32_error};
    }
    if (file.filesize().QuadPart > static_cast<LONGLONG>(kMaxIccBytes))
    {
        return {Status::FileSizeUnsupported, ERROR_FILE_TOO_LARGE};
    }
    profile = ColorProfile::OpenFromMemory(file.data(), file.filesize().LowPart);
    if (!profile.IsValid())
    {
        return {Status::InvalidProfile, ERROR_SUCCESS};
    }
    if (!profile.IsCmyk())
    {
        return {Status::WrongColorSpace, ERROR_SUCCESS};
    }
    if (!CreateSrgbTransform(profile.get(), TYPE_CMYK_8_REV))
    {
        return {Status::InvalidProfile, ERROR_SUCCESS};
    }
    return {Status::Valid, ERROR_SUCCESS};
}
} // namespace

ImgItem::DefaultICCProfileLoadResult ImgItem::LoadDefaultICCProfile()
{
    CriticalSectionLock lock(DefaultICCProfileCriticalSection);
    if (DefaultICCProfile.IsValid())
    {
        return {DefaultICCProfileLoadStatus::AlreadyLoaded, ERROR_SUCCESS};
    }

    TCHAR appdatapath[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPath(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, appdatapath)))
    {
        TCHAR imgvwappdatapath[MAX_PATH]{};
        TCHAR iccpath[MAX_PATH]{};
        if (PathCombine(imgvwappdatapath, appdatapath, ImgSettings::kAppDataPath) != nullptr &&
            PathCombine(iccpath, imgvwappdatapath, kDefaultICCProfileFilename) != nullptr && PathFileExists(iccpath))
        {
            FileMapView file;
            ColorProfile profile;
            if (OpenCmykProfile(iccpath, file, profile).Succeeded())
            {
                DefaultICCProfile = std::move(profile);
                DefaultICCProfileSource = CmykProfileSource::UserDefault;
                return {DefaultICCProfileLoadStatus::UserDefaultLoaded, ERROR_SUCCESS};
            }
        }
    }

    const auto resource = FindResource(nullptr, MAKEINTRESOURCE(IDR_DEFAULT_CMYK_ICC), RT_RCDATA);
    if (resource == nullptr)
    {
        return {DefaultICCProfileLoadStatus::BundledResourceUnavailable, GetLastError()};
    }

    const auto resource_size = SizeofResource(nullptr, resource);
    const auto resource_handle = LoadResource(nullptr, resource);
    const auto resource_data = resource_handle == nullptr ? nullptr : LockResource(resource_handle);
    if (resource_data == nullptr || resource_size == 0)
    {
        return {DefaultICCProfileLoadStatus::BundledResourceUnavailable,
                resource_data == nullptr ? GetLastError() : ERROR_RESOURCE_DATA_NOT_FOUND};
    }

    DefaultICCProfile = ColorProfile::OpenFromMemory(resource_data, resource_size);
    if (!DefaultICCProfile.IsValid())
    {
        return {DefaultICCProfileLoadStatus::BundledProfileInvalid, ERROR_SUCCESS};
    }
    if (!DefaultICCProfile.IsCmyk())
    {
        DefaultICCProfile.Reset();
        return {DefaultICCProfileLoadStatus::BundledProfileWrongColorSpace, ERROR_SUCCESS};
    }

    DefaultICCProfileSource = CmykProfileSource::BundledFallback;
    return {DefaultICCProfileLoadStatus::BundledFallbackLoaded, ERROR_SUCCESS};
}

void ImgItem::UnloadDefaultICCProfile()
{
    CriticalSectionLock lock(DefaultICCProfileCriticalSection);
    DefaultICCProfile.Reset();
    DefaultICCProfileSource = CmykProfileSource::None;
}

ImgItem::DefaultICCProfileResetResult ImgItem::ResetDefaultICCProfile()
{
    TCHAR appdatapath[MAX_PATH]{};
    const auto appdataresult = SHGetFolderPath(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, appdatapath);
    if (FAILED(appdataresult))
    {
        return {DefaultICCProfileResetStatus::AppDataPathFailed, appdataresult};
    }

    TCHAR imgvwappdatapath[MAX_PATH]{};
    if (PathCombine(imgvwappdatapath, appdatapath, ImgSettings::kAppDataPath) == nullptr)
    {
        return {DefaultICCProfileResetStatus::PathConstructionFailed, HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)};
    }

    TCHAR iccpath[MAX_PATH]{};
    if (PathCombine(iccpath, imgvwappdatapath, kDefaultICCProfileFilename) == nullptr)
    {
        return {DefaultICCProfileResetStatus::PathConstructionFailed, HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)};
    }

    if (!DeleteFile(iccpath))
    {
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        {
            return {DefaultICCProfileResetStatus::DeleteFailed, HRESULT_FROM_WIN32(error)};
        }
    }

    UnloadDefaultICCProfile();
    return {DefaultICCProfileResetStatus::Succeeded, S_OK};
}

ImgItem::CmykProfileValidationResult ImgItem::ValidateCMYKICCProfile(const std::wstring& filepath)
{
    FileMapView file;
    ColorProfile profile;
    return OpenCmykProfile(filepath, file, profile);
}

ImgItem::CmykProfileValidationResult ImgItem::InstallCMYKICCProfile(const std::wstring& filepath,
                                                                    const std::wstring& directory)
{
    FileMapView file;
    ColorProfile profile;
    const auto validation = OpenCmykProfile(filepath, file, profile);
    if (!validation.Succeeded())
    {
        return validation;
    }

    wchar_t destination[MAX_PATH]{};
    if (!PathCombineW(destination, directory.c_str(), kDefaultICCProfileFilename))
    {
        return {CmykProfileValidationStatus::StoreFailed, ERROR_INSUFFICIENT_BUFFER};
    }
    const auto created = SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);
    if (created != ERROR_SUCCESS && created != ERROR_ALREADY_EXISTS)
    {
        return {CmykProfileValidationStatus::StoreFailed, static_cast<DWORD>(created)};
    }

    // Publish exactly the bytes we validated. A failed write must preserve the previous override.
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(directory.c_str(), L"icc", 0, temporary))
    {
        return {CmykProfileValidationStatus::StoreFailed, GetLastError()};
    }
    Win32Handle output(CreateFileW(temporary, GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING, FILE_ATTRIBUTE_NORMAL,
                                   nullptr));
    const auto size = file.filesize().LowPart;
    DWORD written{};
    DWORD error = ERROR_SUCCESS;
    if (!output.valid() || !WriteFile(output.get(), file.data(), size, &written, nullptr))
    {
        error = GetLastError();
    }
    else if (written != size)
    {
        error = ERROR_WRITE_FAULT;
    }
    output.reset();
    file.Close();
    if (error == ERROR_SUCCESS &&
        !MoveFileExW(temporary, destination, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        error = GetLastError();
    }
    if (error != ERROR_SUCCESS)
    {
        DeleteFileW(temporary);
        return {CmykProfileValidationStatus::StoreFailed, error};
    }
    return validation;
}

IccTransform ImgItem::CreateDefaultCmykTransform()
{
    // Keep the selected profile alive through transform creation. Win32 critical sections are recursive.
    CriticalSectionLock lock(DefaultICCProfileCriticalSection);
    LoadDefaultICCProfile();
    cmykprofilesource_ = DefaultICCProfileSource;
    auto transform = CreateSrgbTransform(DefaultICCProfile.get(), TYPE_CMYK_8_REV);
    iccprofileloadfailed_ = !transform;
    return transform;
}
