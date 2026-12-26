#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/DesktopHost.hpp"
#include "core/IconGridManager.hpp"
#include "core/WinEventWatcher.hpp"
#include "widgets/ClockWidget.hpp"

namespace {

constexpr UINT WM_DESKTOP_ICON_EVENT = WM_APP + 42;
constexpr UINT_PTR kCollisionTimerId = 2001;
constexpr UINT kCollisionDebounceMs = 60;

std::wstring GetWindowClassText(HWND hwnd) {
    if (hwnd == nullptr) {
        return L"(null)";
    }
    wchar_t buf[128]{};
    ::GetClassNameW(hwnd, buf, static_cast<int>(sizeof(buf) / sizeof(wchar_t)));
    return buf;
}

int RunDiagnostics() {
    HANDLE stdOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    bool needConsole = (stdOut == nullptr || stdOut == INVALID_HANDLE_VALUE);
    if (needConsole) {
        if (!::AttachConsole(ATTACH_PARENT_PROCESS)) {
            ::AllocConsole();
        }
        FILE* out = nullptr;
        freopen_s(&out, "CONOUT$", "w", stdout);
    }

    voidshell::DesktopHost host;
    if (!host.Locate()) {
        std::wprintf(L"[VoidShell] ERROR: No se encontró SHELLDLL_DefView / SysListView32.\n");
        std::fflush(stdout);
        return 1;
    }

    const auto& h = host.handles();
    std::wprintf(L"=== VoidShell Diagnostics ===\n");
    std::wprintf(L"Progman         : 0x%p\n", h.progman);
    std::wprintf(L"HostParent      : 0x%p (%s)\n", h.hostParent, GetWindowClassText(h.hostParent).c_str());
    std::wprintf(L"SHELLDLL_DefView: 0x%p\n", h.defView);
    std::wprintf(L"SysListView32   : 0x%p\n", h.listView);
    std::wprintf(L"explorer.exe PID: %lu\n", h.explorerPid);

    voidshell::IconGridManager grid;
    grid.Attach(h.listView, h.explorerPid);
    grid.RefreshMetrics();

    const auto& m = grid.metrics();
    std::wprintf(L"Cell Spacing    : %d x %d px\n", m.cellWidth, m.cellHeight);
    std::wprintf(L"Inferred Origin : (%d, %d)\n", m.originX, m.originY);
    std::wprintf(L"WorkArea Client : (%ld, %ld) - (%ld, %ld)\n",
        m.workAreaClient.left, m.workAreaClient.top, m.workAreaClient.right, m.workAreaClient.bottom);
    std::wprintf(L"Grid Bounds     : cols [%d..%d], rows [%d..%d]\n",
        m.minCol, m.maxCol, m.minRow, m.maxRow);
    std::wprintf(L"AutoArrange     : %s\n", grid.IsAutoArrangeEnabled() ? L"ON (blocks LVM_SETITEMPOSITION)" : L"OFF");
    std::wprintf(L"SnapToGrid      : %s\n", grid.IsSnapToGridEnabled() ? L"ON" : L"OFF");

    const auto icons = grid.ReadIcons();
    std::wprintf(L"Icon Count      : %zu\n", icons.size());
    const std::size_t sample = icons.size() < 5 ? icons.size() : 5;
    for (std::size_t i = 0; i < sample; ++i) {
        const auto& ic = icons[i];
        std::wprintf(L"  [%d] pos=(%ld, %ld) cell=(%d, %d)\n",
            ic.index, ic.position.x, ic.position.y, ic.cell.col, ic.cell.row);
    }

    std::fflush(stdout);
    return 0;
}

class VoidShellApp {
public:
    explicit VoidShellApp(HINSTANCE hInstance) : hInstance_(hInstance) {}

    bool Initialize() {
        taskbarCreatedMsg_ = ::RegisterWindowMessageW(L"TaskbarCreated");

        if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
            return false;
        }
        if (FAILED(::DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
            return false;
        }

        if (!host_.Locate()) {
            ::MessageBoxW(
                nullptr,
                L"No se pudo localizar SHELLDLL_DefView / SysListView32 en explorer.exe.",
                L"VoidShell",
                MB_ICONERROR | MB_OK
            );
            return false;
        }

        grid_.Attach(host_.handles().listView, host_.handles().explorerPid);
        grid_.RefreshMetrics();

        // Default placement: top-right 2x2 cell block inside the primary work area.
        currentCell_ = ComputePresetCell(voidshell::ClockSnapPreset::TopRight);
        const RECT initRectLv = grid_.CellSpanToRect(
            currentCell_,
            voidshell::ClockWidget::kGridCols,
            voidshell::ClockWidget::kGridRows
        );
        const RECT initRectParent = host_.ListViewToDefView(initRectLv);

        widget_ = std::make_unique<voidshell::ClockWidget>(d2dFactory_.Get(), dwriteFactory_.Get());
        if (!widget_->Create(
                hInstance_,
                L"VoidShell_ClockWidget",
                L"VoidShell Clock",
                initRectParent.right - initRectParent.left,
                initRectParent.bottom - initRectParent.top)) {
            return false;
        }

        if (!host_.AnchorWidget(widget_->hwnd())) {
            ::MessageBoxW(
                nullptr,
                L"SetParent(hwndWidget, hwndDefView) falló al anclar el widget al escritorio.",
                L"VoidShell",
                MB_ICONERROR | MB_OK
            );
            return false;
        }

        WireCallbacks();
        ApplyGridPlacement(currentCell_, true);
        widget_->ShowInactive();
        widget_->StartClockTimer();

        watcher_.Start(
            host_.handles().explorerPid,
            host_.handles().listView,
            widget_->hwnd(),
            WM_DESKTOP_ICON_EVENT
        );

        return true;
    }

    int Run() {
        MSG msg{};
        while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }

        watcher_.Stop();
        if (widget_) {
            widget_->StopClockTimer();
            widget_->Destroy();
        }
        return static_cast<int>(msg.wParam);
    }

private:
    voidshell::CellCoord ComputePresetCell(voidshell::ClockSnapPreset preset) const noexcept {
        const auto& m = grid_.metrics();
        switch (preset) {
        case voidshell::ClockSnapPreset::TopLeft:
            return grid_.ClampCellSpan({ m.minCol, m.minRow }, voidshell::ClockWidget::kGridCols, voidshell::ClockWidget::kGridRows);
        case voidshell::ClockSnapPreset::BottomRight:
            return grid_.ClampCellSpan(
                { m.maxCol - voidshell::ClockWidget::kGridCols + 1, m.maxRow - voidshell::ClockWidget::kGridRows + 1 },
                voidshell::ClockWidget::kGridCols,
                voidshell::ClockWidget::kGridRows
            );
        case voidshell::ClockSnapPreset::TopRight:
        default:
            return grid_.ClampCellSpan(
                { m.maxCol - voidshell::ClockWidget::kGridCols + 1, m.minRow },
                voidshell::ClockWidget::kGridCols,
                voidshell::ClockWidget::kGridRows
            );
        }
    }

    void ApplyGridPlacement(voidshell::CellCoord cell, bool resolveCollisions) {
        currentCell_ = grid_.ClampCellSpan(
            cell,
            voidshell::ClockWidget::kGridCols,
            voidshell::ClockWidget::kGridRows
        );

        const RECT lvRect = grid_.CellSpanToRect(
            currentCell_,
            voidshell::ClockWidget::kGridCols,
            voidshell::ClockWidget::kGridRows
        );
        const RECT parentRect = host_.ListViewToDefView(lvRect);

        widget_->SetBounds(
            parentRect.left,
            parentRect.top,
            parentRect.right - parentRect.left,
            parentRect.bottom - parentRect.top
        );

        if (resolveCollisions) {
            RunCollisionPass();
        } else {
            UpdateWidgetStatus({});
        }
        widget_->Render();
    }

    void RunCollisionPass() {
        if (inCollisionPass_ || !widget_ || !host_.IsAlive()) {
            return;
        }

        inCollisionPass_ = true;
        const RECT widgetLvRect = grid_.CellSpanToRect(
            currentCell_,
            voidshell::ClockWidget::kGridCols,
            voidshell::ClockWidget::kGridRows
        );
        const std::vector<RECT> protectedRects{ widgetLvRect };
        const auto report = grid_.ResolveCollisions(protectedRects);
        UpdateWidgetStatus(report);
        inCollisionPass_ = false;
    }

    void UpdateWidgetStatus(const voidshell::CollisionReport& report) {
        if (!widget_) {
            return;
        }
        voidshell::ClockStatusInfo info{};
        info.cellWidth = grid_.metrics().cellWidth;
        info.cellHeight = grid_.metrics().cellHeight;
        info.gridCol = currentCell_.col;
        info.gridRow = currentCell_.row;
        info.totalIcons = report.totalIcons > 0 ? report.totalIcons : static_cast<int>(grid_.ReadIcons().size());
        info.movedIcons = report.movedIcons;
        info.autoArrangeEnabled = grid_.IsAutoArrangeEnabled();
        info.hostClass = GetWindowClassText(host_.handles().hostParent);
        widget_->SetStatusInfo(std::move(info));
    }

    void ReattachAfterExplorerRestart() {
        watcher_.Stop();
        if (!host_.Locate()) {
            return;
        }
        grid_.Attach(host_.handles().listView, host_.handles().explorerPid);
        grid_.RefreshMetrics();
        host_.AnchorWidget(widget_->hwnd());
        ApplyGridPlacement(currentCell_, true);
        watcher_.Start(
            host_.handles().explorerPid,
            host_.handles().listView,
            widget_->hwnd(),
            WM_DESKTOP_ICON_EVENT
        );
    }

    void WireCallbacks() {
        widget_->SetMoveCallback([this](POINT newTopLeftInParent, bool finishedDrag) {
            if (!finishedDrag) {
                return;
            }
            const RECT tmpParent{ newTopLeftInParent.x, newTopLeftInParent.y, newTopLeftInParent.x + 1, newTopLeftInParent.y + 1 };
            const RECT tmpLv = host_.DefViewToListView(tmpParent);
            const auto snappedCell = grid_.PointToCell({ tmpLv.left, tmpLv.top });
            ApplyGridPlacement(snappedCell, true);
        });

        widget_->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            ApplyGridPlacement(currentCell_, true);
        });

        widget_->SetPresetCallback([this](voidshell::ClockSnapPreset preset) {
            grid_.RefreshMetrics();
            ApplyGridPlacement(ComputePresetCell(preset), true);
        });

        widget_->SetExitCallback([]() {
            ::PostQuitMessage(0);
        });

        widget_->SetCustomMessageHandler([this](HWND hwnd, UINT msg, WPARAM wParam, LPARAM /*lParam*/, LRESULT& outResult) -> bool {
            if (msg == WM_DESKTOP_ICON_EVENT) {
                if (!inCollisionPass_ && !widget_->isDragging()) {
                    ::SetTimer(hwnd, kCollisionTimerId, kCollisionDebounceMs, nullptr);
                }
                outResult = 0;
                return true;
            }

            if (msg == WM_TIMER && wParam == kCollisionTimerId) {
                ::KillTimer(hwnd, kCollisionTimerId);
                if (!widget_->isDragging()) {
                    RunCollisionPass();
                }
                outResult = 0;
                return true;
            }

            if (msg == WM_DISPLAYCHANGE || msg == WM_SETTINGCHANGE) {
                if (host_.IsAlive()) {
                    grid_.RefreshMetrics();
                    ApplyGridPlacement(currentCell_, true);
                }
                outResult = 0;
                return false;
            }

            if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
                ReattachAfterExplorerRestart();
                outResult = 0;
                return true;
            }

            return false;
        });
    }

    HINSTANCE hInstance_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool inCollisionPass_ = false;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;

    voidshell::DesktopHost host_;
    voidshell::IconGridManager grid_;
    voidshell::WinEventWatcher watcher_;
    std::unique_ptr<voidshell::ClockWidget> widget_;
    voidshell::CellCoord currentCell_{};
};

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR lpCmdLine, int /*nCmdShow*/) {
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (lpCmdLine != nullptr && ::wcsstr(lpCmdLine, L"--diagnose") != nullptr) {
        return RunDiagnostics();
    }

    VoidShellApp app(hInstance);
    if (!app.Initialize()) {
        return 1;
    }

    return app.Run();
}
