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
#include "core/WinEventWatcher.hpp"
#include "ui/TrayIcon.hpp"
#include "ui/WidgetManagerWindow.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp"

namespace voidshell {

class VoidShellApp {
public:
    explicit VoidShellApp(HINSTANCE hInstance);
    ~VoidShellApp();

    VoidShellApp(const VoidShellApp&) = delete;
    VoidShellApp& operator=(const VoidShellApp&) = delete;

    bool Initialize();
    int Run();

private:
    static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleHostMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateHostWindow();
    void LoadInitialWidgets();
    void SaveConfig() const;
    void UpdateTrayTooltip();
    void ShowTrayContextMenu();

    ClockWidget* FindWidget(std::uint32_t id) const noexcept;
    std::vector<ClockConfig> GetWidgetConfigs() const;
    std::vector<RECT> CollectProtectedRects(std::uint32_t excludeId = 0) const;

    CellCoord ComputePresetCell(ClockSnapPreset preset, int cols, int rows) const noexcept;
    bool SpawnWidget(const ClockConfig& config, bool resolveCollisions);
    std::uint32_t AddNewWidget(ClockStyle initialStyle);
    void UpdateWidgetConfig(const ClockConfig& updated, bool sizeChanged);
    void RemoveWidget(std::uint32_t id);
    void RemoveAllWidgets();
    void SnapWidget(std::uint32_t id, ClockSnapPreset preset);
    void ApplyWidgetPlacement(ClockWidget* widget, CellCoord cell, bool resolveCollisions);
    void RunUnifiedCollisionPass();
    void UpdateAllWidgetStatuses();
    void ReattachAfterExplorerRestart();
    void OpenManager(std::uint32_t selectId = 0);

    HINSTANCE hInstance_ = nullptr;
    HWND hostHwnd_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    bool inCollisionPass_ = false;
    std::uint32_t nextWidgetId_ = 1;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    DesktopHost desktopHost_;
    IconGridManager grid_;
    WinEventWatcher watcher_;
    TrayIcon trayIcon_;
    std::unique_ptr<WidgetManagerWindow> manager_;
    std::vector<std::unique_ptr<ClockWidget>> widgets_;

    static constexpr UINT WM_TRAY_ICON = WM_APP + 10;
    static constexpr UINT WM_DESKTOP_ICON_EVENT = WM_APP + 42;
    static constexpr UINT WM_REMOVE_WIDGET_ASYNC = WM_APP + 50;
    static constexpr UINT_PTR kCollisionTimerId = 2001;
    static constexpr UINT kCollisionDebounceMs = 60;
};

} // namespace voidshell
