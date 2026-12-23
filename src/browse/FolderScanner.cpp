#include "FolderScanner.h"

#include "FindHandle.h"
#include "ImgFormatResolver.h"

namespace
{
bool Cancelled(const FolderScanCallbacks& callbacks)
{
    return callbacks.cancelled && callbacks.cancelled();
}

// Enumerate one level at a time. The find handle closes before opening the next directory.
DWORD ScanLevel(const std::wstring& folder, const FolderScanCallbacks& callbacks, std::vector<std::wstring>* pending)
{
    WIN32_FIND_DATAW entry{};
    const auto pattern = folder + L"*";
    FindHandle handle(FindFirstFileW(pattern.c_str(), &entry));
    if (!handle.valid())
    {
        const auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error;
    }

    do
    {
        if (Cancelled(callbacks))
        {
            return ERROR_SUCCESS;
        }
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !lstrcmpW(entry.cFileName, L".") ||
                !lstrcmpW(entry.cFileName, L".."))
            {
                continue;
            }
            const auto child = folder + entry.cFileName + L"\\";
            if (pending)
            {
                pending->push_back(child);
            }
            else if (callbacks.folder_found)
            {
                callbacks.folder_found(child);
            }
        }
        else if (callbacks.file_found)
        {
            const auto path = folder + entry.cFileName;
            const auto format = ImgFormatResolver::Resolve(path);
            if (format != ImgItem::Format::Unsupported)
            {
                callbacks.file_found(path, format);
            }
        }
    } while (FindNextFileW(handle.get(), &entry));

    const auto error = GetLastError();
    return error == ERROR_NO_MORE_FILES ? ERROR_SUCCESS : error;
}

FolderScanResult Walk(std::vector<std::wstring> pending, bool recursive, bool explicit_root,
                      const FolderScanCallbacks& callbacks)
{
    FolderScanResult result;
    while (!pending.empty() && !Cancelled(callbacks))
    {
        auto folder = std::move(pending.back());
        pending.pop_back();
        DWORD error = ERROR_SUCCESS;
        if (!explicit_root)
        {
            // A child cached during the flat scan may have been replaced by a junction before F9.
            const auto path = folder.substr(0, folder.size() - 1);
            const auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES)
            {
                error = GetLastError();
            }
            else if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
            {
                continue;
            }
        }
        explicit_root = false;
        if (error == ERROR_SUCCESS)
        {
            error = ScanLevel(folder, callbacks, recursive ? &pending : nullptr);
        }
        if (error != ERROR_SUCCESS && result.Succeeded())
        {
            result = {FolderScanStatus::EnumerationFailed, error};
        }
    }
    if (Cancelled(callbacks))
    {
        return {FolderScanStatus::Cancelled, ERROR_SUCCESS};
    }
    return result;
}
} // namespace

FolderScanResult FolderScanner::Scan(const std::wstring& folderpath, bool recursive,
                                     const FolderScanCallbacks& callbacks) const
{
    return Walk({folderpath}, recursive, true, callbacks);
}

FolderScanResult FolderScanner::ScanFolders(const std::vector<std::wstring>& folderpaths,
                                            const FolderScanCallbacks& callbacks) const
{
    return Walk(folderpaths, true, false, callbacks);
}
