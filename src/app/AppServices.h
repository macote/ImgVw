#pragma once

#include "AppViewState.h"

// Scan and removal completions run on the UI thread, including cancellation.
class IFileSystem
{
  public:
    struct ScanRequest
    {
        PlatformPath path;
        bool recursive{};
        std::vector<PlatformPath> subfolders;
    };
    struct ScanBatch
    {
        std::vector<PlatformPath> paths;
        std::vector<PlatformPath> subfolders;
        bool complete{};
        bool incomplete_tree{};
    };
    using ScanResult = Result<ScanBatch>;
    using Receive = std::function<void(ScanResult)>;
    virtual ~IFileSystem() = default;
    // Ordered batches end with a final batch or an error. Only the controller mutates the live list.
    virtual void Scan(ScanRequest request, Receive receive) = 0;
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
