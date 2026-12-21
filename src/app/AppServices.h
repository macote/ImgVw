#pragma once

#include "AppViewState.h"

// Scan and removal completions run on the UI thread, including cancellation.
class IFileSystem
{
  public:
    using ScanResult = Result<std::shared_ptr<ImgFileList>>;
    virtual ~IFileSystem() = default;
    virtual void Scan(const PlatformPath& path, bool recursive, std::function<void(ScanResult)> complete) = 0;
    virtual void CancelScan() = 0;
};

class IFileOperations
{
  public:
    virtual ~IFileOperations() = default;
    virtual void Remove(std::size_t screen, const std::any& identity, bool permanent,
                        std::function<void(Result<void>)> complete) = 0;
};

class IUiDispatcher
{
  public:
    virtual ~IUiDispatcher() = default;
    virtual void Post(std::function<void()> action) = 0;
};

class ITimer
{
  public:
    virtual ~ITimer() = default;
    virtual void Arm(unsigned milliseconds, std::function<void()> action) = 0;
    virtual void Cancel() = 0;
};

class IColorProfileStore
{
  public:
    virtual ~IColorProfileStore() = default;
    virtual Result<void> Save(const std::string& uri) = 0;
    virtual Result<void> Reset() = 0;
};

class IResourceProvider
{
  public:
    virtual ~IResourceProvider() = default;
    virtual Result<PixelBufferLease> BundledCmykProfile() const = 0;
};
