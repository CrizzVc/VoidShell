#pragma once

#include <windows.h>
#include <shellapi.h>

namespace voidshell {

class TrayIcon {
public:
    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HWND ownerHwnd, UINT callbackMessage, const wchar_t* tooltip);
    void Restore();
    void UpdateTooltip(const wchar_t* tooltip);
    void Destroy() noexcept;

    bool active() const noexcept { return added_; }

private:
    static HICON CreateVoidShellIcon() noexcept;

    NOTIFYICONDATAW nid_{};
    HICON icon_ = nullptr;
    bool added_ = false;
};

} // namespace voidshell
