#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "core/DesktopHost.hpp"
#include "core/IconGridManager.hpp"
#include "core/MediaMonitor.hpp"
#include "core/WinEventWatcher.hpp"
#include "ui/TrayIcon.hpp"
#include "ui/WidgetManagerWindow.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/AppWidget.hpp"
#include "widgets/ClockWidget.hpp"
#include "widgets/CalendarWidget.hpp"
#include "widgets/ImageWidget.hpp"
#include "widgets/MusicWidget.hpp"

namespace voidshell {

class VoidShellApp {
public:
    explicit VoidShellApp(HINSTANCE hInstance);
    ~VoidShellApp();

    VoidShellApp(const VoidShellApp&) = delete;
    VoidShellApp& operator=(const VoidShellApp&) = delete;

    bool Initialize(bool picking = false);
    void OpenPicker(POINT anchor, bool wallpapers = false);
    int Run();

private:
    struct ActiveWidgetEntry {
        std::unique_ptr<ClockWidget> clock;
        std::unique_ptr<CalendarWidget> calendar;
        std::unique_ptr<MusicWidget> music;
        std::unique_ptr<ImageWidget> image;
        std::unique_ptr<AppWidget> app;

        LayeredWidget* base() const noexcept {
            if (clock) return clock.get();
            if (calendar) return calendar.get();
            if (music) return music.get();
            if (image) return image.get();
            return app.get();
        }
        const ClockConfig& config() const noexcept {
            if (clock) return clock->config();
            if (calendar) return calendar->config();
            if (music) return music->config();
            if (image) return image->config();
            return app->config();
        }
        HWND hwnd() const noexcept {
            return base() ? base()->hwnd() : nullptr;
        }
        bool isDragging() const noexcept {
            return base() ? base()->isDragging() : false;
        }
        void SetGridCell(int col, int row) noexcept {
            if (clock) clock->SetGridCell(col, row);
            if (calendar) calendar->SetGridCell(col, row);
            if (music) music->SetGridCell(col, row);
            if (image) image->SetGridCell(col, row);
            if (app) app->SetGridCell(col, row);
        }
        void SetStatusInfo(const ClockStatusInfo& info) {
            if (clock) clock->SetStatusInfo(info);
            if (calendar) calendar->SetStatusInfo(info);
            if (music) music->SetStatusInfo(info);
            if (image) image->SetStatusInfo(info);
            if (app) app->SetStatusInfo(info);
        }
        void SetConfig(const ClockConfig& cfg, bool redraw) {
            if (clock) clock->SetConfig(cfg, redraw);
            if (calendar) calendar->SetConfig(cfg, redraw);
            if (music) music->SetConfig(cfg, redraw);
            if (image) image->SetConfig(cfg, redraw);
            if (app) app->SetConfig(cfg, redraw);
        }
        void StopAndDestroy() noexcept {
            if (clock) {
                clock->StopClockTimer();
                clock->Destroy();
            }
            if (calendar) {
                calendar->StopCalendarTimer();
                calendar->Destroy();
            }
            if (music) {
                music->StopMusicTimer();
                music->Destroy();
            }
            if (image) {
                image->Destroy();
            }
            if (app) {
                app->Destroy();
            }
        }
    };

    static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleHostMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateHostWindow();
    void LoadInitialWidgets();
    void SaveConfig() const;
    void UpdateTrayTooltip();
    void ShowTrayContextMenu();

    ActiveWidgetEntry* FindWidget(std::uint32_t id) noexcept;
    std::vector<ClockConfig> GetWidgetConfigs() const;
    std::vector<RECT> CollectProtectedRects(std::uint32_t excludeId = 0) const;

    CellCoord ComputePresetCell(ClockSnapPreset preset, int cols, int rows) const noexcept;
    bool SpawnWidget(const ClockConfig& config, bool resolveCollisions);
    std::uint32_t AddNewWidget(WidgetKind kind, ClockStyle initialStyle, MusicStyle initialMusicStyle);
    std::uint32_t AddNewImageWidget(const std::wstring& imagePath);
    std::uint32_t AddNewAppWidget(const std::wstring& shortcutPath);
    void UpdateWidgetConfig(const ClockConfig& updated, bool sizeChanged);
    void RemoveWidget(std::uint32_t id);
    void RemoveAllWidgets();
    bool ApplyDesktop(const std::wstring& name, std::wstring& error);
    void SnapWidget(std::uint32_t id, ClockSnapPreset preset);
    void ApplyWidgetPlacement(ActiveWidgetEntry* entry, CellCoord cell, bool resolveCollisions);
    void RunUnifiedCollisionPass();
    void UpdateAllWidgetStatuses();
    void ReattachAfterExplorerRestart();
    void OpenManager(std::uint32_t selectId = 0);

    HINSTANCE hInstance_ = nullptr;
    POINT pickerAnchor_{};
    bool pickerPending_ = false;
    CellCoord PreferredCell(const ClockConfig& cfg);
    HWND hostHwnd_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    bool inCollisionPass_ = false;
    std::uint32_t nextWidgetId_ = 1;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    DesktopHost desktopHost_;
    IconGridManager grid_;
    WinEventWatcher watcher_;
    MediaMonitor mediaMonitor_;
    TrayIcon trayIcon_;
    std::unique_ptr<WidgetManagerWindow> manager_, picker_;
    std::vector<ActiveWidgetEntry> widgets_;

    static constexpr UINT WM_TRAY_ICON = WM_APP + 10;
    static constexpr UINT WM_DESKTOP_ICON_EVENT = WM_APP + 42;
    static constexpr UINT WM_REMOVE_WIDGET_ASYNC = WM_APP + 50;
    static constexpr UINT_PTR kCollisionTimerId = 2001;
    static constexpr UINT kCollisionDebounceMs = 60;
};

} // namespace voidshell
