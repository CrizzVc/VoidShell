#include "core/DesktopHost.hpp"

namespace voidshell {

namespace {

struct WorkerSearchContext {
    HWND hostParent = nullptr;
    HWND defView = nullptr;
};

} // namespace

BOOL CALLBACK DesktopHost::EnumWorkerWProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<WorkerSearchContext*>(lParam);
    wchar_t className[64]{};
    if (::GetClassNameW(hwnd, className, static_cast<int>(sizeof(className) / sizeof(wchar_t))) == 0) {
        return TRUE;
    }

    if (::lstrcmpW(className, L"WorkerW") != 0) {
        return TRUE;
    }

    HWND defView = ::FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView != nullptr) {
        ctx->hostParent = hwnd;
        ctx->defView = defView;
        return FALSE;
    }
    return TRUE;
}

bool DesktopHost::Locate() {
    handles_ = {};

    handles_.progman = ::FindWindowW(L"Progman", nullptr);
    if (handles_.progman != nullptr) {
        HWND defView = ::FindWindowExW(handles_.progman, nullptr, L"SHELLDLL_DefView", nullptr);
        if (defView != nullptr) {
            handles_.hostParent = handles_.progman;
            handles_.defView = defView;
        }
    }

    // If SHELLDLL_DefView is hosted under a top-level WorkerW (classic Win10 / slideshow / 0x052C), find it.
    if (handles_.defView == nullptr) {
        WorkerSearchContext ctx{};
        ::EnumWindows(&DesktopHost::EnumWorkerWProc, reinterpret_cast<LPARAM>(&ctx));
        handles_.hostParent = ctx.hostParent;
        handles_.defView = ctx.defView;
    }

    if (handles_.defView == nullptr) {
        return false;
    }

    handles_.listView = ::FindWindowExW(handles_.defView, nullptr, L"SysListView32", L"FolderView");
    if (handles_.listView == nullptr) {
        handles_.listView = ::FindWindowExW(handles_.defView, nullptr, L"SysListView32", nullptr);
    }

    if (handles_.listView == nullptr) {
        handles_.defView = nullptr;
        handles_.hostParent = nullptr;
        return false;
    }

    DWORD pid = 0;
    ::GetWindowThreadProcessId(handles_.listView, &pid);
    handles_.explorerPid = pid;

    return handles_.valid();
}

bool DesktopHost::IsAlive() const noexcept {
    if (!handles_.valid()) {
        return false;
    }
    return ::IsWindow(handles_.defView) != FALSE && ::IsWindow(handles_.listView) != FALSE;
}

bool DesktopHost::AnchorWidget(HWND widget) const noexcept {
    if (!handles_.valid() || widget == nullptr || !::IsWindow(widget)) {
        return false;
    }

    ::SetLastError(ERROR_SUCCESS);
    HWND prevParent = ::SetParent(widget, handles_.defView);
    if (prevParent == nullptr && ::GetLastError() != ERROR_SUCCESS) {
        return false;
    }

    // Keep the widget inside SHELLDLL_DefView's Z-order, right above SysListView32 so it remains
    // visible and interactive while staying behind all regular application windows and surviving Win+D.
    ::SetWindowPos(
        widget,
        HWND_TOP,
        0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED
    );

    return true;
}

RECT DesktopHost::ListViewToDefView(const RECT& listViewRect) const noexcept {
    RECT rc = listViewRect;
    if (handles_.valid()) {
        ::MapWindowPoints(handles_.listView, handles_.defView, reinterpret_cast<LPPOINT>(&rc), 2);
    }
    return rc;
}

RECT DesktopHost::DefViewToListView(const RECT& defViewRect) const noexcept {
    RECT rc = defViewRect;
    if (handles_.valid()) {
        ::MapWindowPoints(handles_.defView, handles_.listView, reinterpret_cast<LPPOINT>(&rc), 2);
    }
    return rc;
}

} // namespace voidshell
