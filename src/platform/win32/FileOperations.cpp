#include "FileOperations.h"
#include "Win32Handle.h"

namespace
{
bool MatchesSource(const std::wstring& path, const BY_HANDLE_FILE_INFORMATION& expected)
{
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    Win32Handle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, share, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    return file.valid() && GetFileInformationByHandle(file.get(), &info) &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           info.dwVolumeSerialNumber == expected.dwVolumeSerialNumber && info.nFileIndexHigh == expected.nFileIndexHigh &&
           info.nFileIndexLow == expected.nFileIndexLow && info.nFileSizeHigh == expected.nFileSizeHigh &&
           info.nFileSizeLow == expected.nFileSizeLow &&
           CompareFileTime(&info.ftCreationTime, &expected.ftCreationTime) == 0 &&
           CompareFileTime(&info.ftLastWriteTime, &expected.ftLastWriteTime) == 0;
}
} // namespace

FileOperationResult FileOperations::Delete(HWND owner, const std::wstring& filepath, FileDeleteMode mode,
                                           const BY_HANDLE_FILE_INFORMATION& expected) const
{
    if (filepath.empty() || filepath.find_first_of(L"*?") != std::wstring::npos ||
        filepath.find(L'\0') != std::wstring::npos)
    {
        return {FileOperationStatus::InvalidPath, 0};
    }

    // Shell undo requires a fully qualified path, including for command-line relative opens.
    wchar_t absolute[MAX_PATH]{};
    const auto length = GetFullPathNameW(filepath.c_str(), MAX_PATH, absolute, nullptr);
    if (!length || length >= MAX_PATH)
    {
        return {FileOperationStatus::InvalidPath, 0};
    }
    if (!MatchesSource(absolute, expected))
    {
        return {FileOperationStatus::Changed, 0};
    }
    if (mode == FileDeleteMode::Permanent)
    {
        if (!DeleteFileW(absolute))
        {
            return {FileOperationStatus::Failed, static_cast<int>(GetLastError())};
        }
        return {FileOperationStatus::Succeeded, 0};
    }

    auto paths = BuildPathList(absolute);
    SHFILEOPSTRUCTW operation{};
    operation.hwnd = owner;
    operation.wFunc = FO_DELETE;
    operation.pFrom = paths.data();
    // Leave shell confirmation enabled, including the warning when undo is unavailable.
    operation.fFlags = FOF_ALLOWUNDO | FOF_WANTNUKEWARNING | FOF_SILENT | FOF_NOERRORUI;

    const auto shellerror = shell_file_operation_(&operation);
    if (operation.fAnyOperationsAborted)
    {
        return {FileOperationStatus::Cancelled, shellerror};
    }

    if (shellerror != 0)
    {
        return {FileOperationStatus::Failed, shellerror};
    }

    return {FileOperationStatus::Succeeded, 0};
}

std::vector<wchar_t> FileOperations::BuildPathList(const std::wstring& filepath)
{
    std::vector<wchar_t> paths(filepath.begin(), filepath.end());
    paths.push_back(L'\0');
    paths.push_back(L'\0');
    return paths;
}
