#pragma once

#include "CachePolicy.h"
#include "ImgItem.h"
#include "Win32Handle.h"
#include <windows.h>
#include <cstddef>
#include <memory>

struct ImgLoaderStats
{
    std::size_t queued{};
    std::size_t loading{};
    std::size_t free_slots{};
    std::size_t maximum_slots{};
    std::size_t notifications{};
    std::size_t notification_failures{};
    DWORD notification_error{ERROR_SUCCESS};
    ULONGLONG loaded{};
    ULONGLONG load_us{};
};

enum class ImgNotificationKind
{
    BrowserState = 1,
    LoadComplete = 2
};

inline ULONG NextImgGeneration()
{
    static volatile LONG generation{};
    auto next = InterlockedIncrement(&generation);
    if (next == 0)
    {
        next = InterlockedIncrement(&generation);
    }
    return static_cast<ULONG>(next);
}

enum class ImgLoaderStartStatus
{
    Started,
    CriticalSectionFailed,
    CreateWorkEventFailed,
    CreateCancelEventFailed,
    CreateSemaphoreFailed,
    CreateThreadFailed
};

struct ImgLoaderStartResult
{
    ImgLoaderStartStatus status{ImgLoaderStartStatus::CreateThreadFailed};
    DWORD win32_error{ERROR_SUCCESS};

    bool Started() const
    {
        return status == ImgLoaderStartStatus::Started;
    }
};

enum class ImgLoaderStopStatus
{
    AlreadyStopped,
    Stopped,
    SignalFailed,
    TimedOut,
    WaitFailed
};

struct ImgLoaderStopResult
{
    ImgLoaderStopStatus status{ImgLoaderStopStatus::AlreadyStopped};
    DWORD win32_error{ERROR_SUCCESS};

    bool Stopped() const
    {
        return status == ImgLoaderStopStatus::AlreadyStopped || status == ImgLoaderStopStatus::Stopped;
    }
};

enum class ImgLoaderQueueStatus
{
    Queued,
    AlreadyPending,
    Reprioritized,
    InvalidItem,
    LoaderUnavailable,
    Stopping,
    SignalFailed
};

struct ImgLoaderQueueResult
{
    ImgLoaderQueueStatus status{ImgLoaderQueueStatus::InvalidItem};
    DWORD win32_error{ERROR_SUCCESS};

    bool Accepted() const
    {
        return status == ImgLoaderQueueStatus::Queued || status == ImgLoaderQueueStatus::AlreadyPending ||
               status == ImgLoaderQueueStatus::Reprioritized;
    }
};

class ImgLoader
{
  public:
    using WorkEventSignal = BOOL(WINAPI*)(HANDLE);
    using NotificationPost = BOOL(WINAPI*)(HWND, UINT, WPARAM, LPARAM);

    static constexpr auto kMaximumLoaderCount = CachePolicy::kDefaultWorkers;
    static constexpr auto kCleanupCycleCountTrigger = 29;
    static constexpr DWORD kDefaultStopTimeoutMilliseconds = 3000;

  public:
    ImgLoader();
#if defined(IMGVW_TESTING)
    explicit ImgLoader(WorkEventSignal workeventsignal);
    ImgLoader(WorkEventSignal workeventsignal, NotificationPost notificationpost);
#endif
    ~ImgLoader() noexcept;
    ImgLoader(const ImgLoader&) = delete;
    ImgLoader& operator=(const ImgLoader&) = delete;
    ImgLoaderQueueResult QueueItem(const std::shared_ptr<ImgItem>& imgitem, BOOL loadnext = FALSE,
                                   ULONG generation = 0);
    void PrioritizeTargetSize(INT targetwidth, INT targetheight);
    void SetNotificationWindow(HWND hwnd, UINT message);
    void RemoveNotificationWindow(HWND hwnd);
    void DiscardQueuedItems();
    void DiscardQueuedItemsForTargetSize(INT targetwidth, INT targetheight);
    ImgLoaderStopResult StopLoading(DWORD timeout_milliseconds = kDefaultStopTimeoutMilliseconds);
    ImgLoaderStartResult start_result() const
    {
        return start_result_;
    }
    ImgLoaderStats GetStats();

  private:
    struct QueuedItem;
    struct State;

    std::shared_ptr<State> state_;
    Win32Handle loopthread_;
    ImgLoaderStartResult start_result_;

  private:
    ImgLoader(WorkEventSignal workeventsignal, NotificationPost notificationpost, int);
    static DWORD Loop(const std::shared_ptr<State>& state);
    static void CleanupItemThreadObjects(const std::shared_ptr<State>& state);
    static QueuedItem GetNextItem(const std::shared_ptr<State>& state);
    static void CompleteItem(const std::shared_ptr<State>& state, const std::shared_ptr<ImgItem>& imgitem,
                             ULONG generation, BOOL notifysemaphore);
    static void NotifyLoadComplete(const std::shared_ptr<State>& state, ULONG generation);
    static DWORD WINAPI StaticThreadLoop(void* context);
    static DWORD WINAPI StaticThreadLoad(void* context);
};
