#pragma once

#include "FrameCache.h"
#include "ImgFileList.h"
#include "InfoOverlayVisibility.h"
#include "SlideShowStateMachine.h"

enum class ScreenState
{
    Empty,
    Scanning,
    NoImages,
    Loading,
    Ready,
    Error
};

struct ScreenView
{
    std::uint64_t generation{};
    ScreenState state{ScreenState::Empty};
    PlatformPath current_path;
    std::string display_path;
    std::optional<StoredFrameHandle> frame;
    ImageSize target{};
    std::string error;
    bool removable{};
};

struct AppViewState
{
    std::uint64_t generation{};
    std::vector<ScreenView> screens{1};
    PlatformPath opened_path;
    ImgFileListProgress sequential;
    ImgFileListProgress random;
    bool can_search_subfolders{};
    bool can_next{};
    bool can_previous{};
    InfoOverlayVisibility overlay;
    bool recursive{};
    bool scanning{};
    bool removing{};
    bool multi{};
    bool close_requested{};
    SlideShowStateMachine slideshow;
    std::string scan_error;
};
