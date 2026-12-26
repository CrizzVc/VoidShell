#pragma once

#include <windows.h>

namespace voidshell {

struct DesktopHandles {
    HWND progman = nullptr;
    HWND hostParent = nullptr;  // Progman or WorkerW that directly owns SHELLDLL_DefView
    HWND defView = nullptr;     // SHELLDLL_DefView
    HWND listView = nullptr;    // SysListView32 (FolderView)
    DWORD explorerPid = 0;

    bool valid() const noexcept {
        return defView != nullptr && listView != nullptr && explorerPid != 0;
    }
};

class DesktopHost {
public:
    bool Locate();
    bool IsAlive() const noexcept;

    // Anchors a widget window as a child of SHELLDLL_DefView (same Z-layer as desktop icons).
    bool AnchorWidget(HWND widget) const noexcept;

    // Converts a rectangle in SysListView32 client coordinates into SHELLDLL_DefView client coordinates.
    RECT ListViewToDefView(const RECT& listViewRect) const noexcept;

    // Converts a rectangle in SHELLDLL_DefView client coordinates into SysListView32 client coordinates.
    RECT DefViewToListView(const RECT& defViewRect) const noexcept;

    const DesktopHandles& handles() const noexcept { return handles_; }

private:
    static BOOL CALLBACK EnumWorkerWProc(HWND hwnd, LPARAM lParam);

    DesktopHandles handles_{};
};

} // namespace voidshell
