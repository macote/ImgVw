#pragma once

#include "AppController.h"
#include "Folder.h"
#include "PlatformFrameCache.h"
#include "ImageFile.h"
#include "Settings.h"

#include <gtk/gtk.h>

namespace ImgvwGtk
{
extern Settings settings;

enum class DragFullscreen
{
    None,
    Starting,
    Moving
};

struct DiagnosticsTargetRow
{
    GtkLabel* resolution{};
    GtkLabel* percent{};
    GtkLabel* frames{};
    GtkLabel* loading{};
    GtkLabel* queued{};
    GtkLabel* bytes{};
    std::vector<GtkWidget*> widgets;
};

struct DiagnosticsOverlay
{
    GtkWidget* root{};
    GtkGrid* grid{};
    GtkWidget* folder_row_label{};
    GtkLabel* folder_position{};
    GtkLabel* folder_total{};
    GtkWidget* slideshow_row_label{};
    GtkWidget* slideshow_row_box{};
    GtkLabel* slideshow_mode{};
    GtkLabel* slideshow_position{};
    GtkLabel* slideshow_total{};
    GtkLabel* slideshow_percent{};
    GtkLabel* slideshow_interval{};
    GtkLabel* cache_frames{};
    GtkLabel* cache_bytes{};
    GtkLabel* cache_hits{};
    GtkLabel* preload_decoded{};
    GtkLabel* preload_active{};
    GtkLabel* preload_queued{};
    GtkLabel* loading_busy{};
    GtkLabel* loading_decoded{};
    GtkLabel* loading_failed{};
    GtkLabel* loading_avg{};
    std::vector<DiagnosticsTargetRow> target_rows;
    GtkLabel* item_label{};
};

struct Browser final : IFileSystem, IFileOperations, ITimer
{
    GtkWindow* window{};
    std::shared_ptr<AppController> controller;
    std::shared_ptr<const AppViewState> view = std::make_shared<AppViewState>();
    std::size_t index{};
    std::shared_ptr<PlatformFrameCache> cache;
    GCancellable* scan{};
    bool delete_pressed{};
    DragFullscreen drag_fullscreen{DragFullscreen::None};
    bool show_path{};
    GtkOverlay* overlay{};
    GtkPopoverMenu* menu{};
    GtkLabel* path_label{};
    DiagnosticsOverlay diagnostics;
    guint refresh{};
    guint timer{};
    GtkWindow* owner{};
    std::vector<GtkWindow*> screens;
    GListModel* monitors{};
    gulong monitor_handler{};
    bool was_fullscreen{};

    ~Browser() override;
    void Initialize(GtkWindow* primary);
    void Present(std::shared_ptr<const AppViewState> state);
    void CloseScreens();
    void Scan(const PlatformPath& path, bool recursive, std::function<void(ScanResult)> complete) override;
    void Remove(std::size_t screen, const std::any& identity, bool permanent,
                std::function<void(Result<void>)> complete) override;
    void Arm(unsigned milliseconds, std::function<void()> action) override;
    GtkWindow* Screen(std::size_t i) const
    {
        return i ? screens.at(i) : window;
    }

    std::shared_ptr<PlatformFrameCache> Cache();

    void Cancel() override
    {
        g_clear_handle_id(&timer, g_source_remove);
    }

    void CancelScan() override
    {
        if (scan)
        {
            g_cancellable_cancel(scan);
            g_clear_object(&scan);
        }
    }

};

Browser& State(GtkWindow* window);
GtkWindow* CreateWindow(GApplication* app, GtkWindow* owner = nullptr);
void SetContent(GtkWindow* window, GtkWidget* child);
void Load(GtkWindow* window, GFile* file);
void ChooseFile(GtkButton*, gpointer window);
void ChooseFolder(GtkButton*, gpointer window);
void MenuClosed(GtkPopover*, gpointer data);
void RightClick(GtkGestureClick* gesture, int, double x, double y, gpointer data);
gboolean KeyPressed(GtkEventControllerKey*, guint key, guint, GdkModifierType modifiers, gpointer data);
gboolean Scroll(GtkEventControllerScroll*, double, double dy, gpointer data);
void SetDiagnostics(GtkWindow* window, bool visible);
GdkModifierType DiagnosticModifier(guint key);
} // namespace ImgvwGtk
