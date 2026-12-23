#pragma once

enum class AppCommand
{
    OpenPath,
    Next,
    Previous,
    First,
    Last,
    Random,
    Reload,
    BrowseSubfolders,
    ToggleSlideshow,
    ToggleRandomSlideshow,
    ToggleMultiMonitorSlideshow,
    ToggleMultiMonitorRandomSlideshow,
    StopSlideshow,
    AdvanceScreen,
    Cancel,
    IncreaseSlideshowSpeed,
    DecreaseSlideshowSpeed,
    DeleteToTrash,
    DeletePermanently,
    SelectDefaultCmykProfile,
    UseBundledCmykProfile,
    ToggleCurrentPath,
    DismissPathForDiagnostics,
    Quit
};
