#pragma once

#include <windows.h>

namespace voidshell {

// Watches EVENT_OBJECT_LOCATIONCHANGE inside explorer.exe's SysListView32 and notifies a target HWND.
class WinEventWatcher {
public:
    WinEventWatcher() = default;
    ~WinEventWatcher();

    WinEventWatcher(const WinEventWatcher&) = delete;
    WinEventWatcher& operator=(const WinEventWatcher&) = delete;

    bool Start(DWORD explorerPid, HWND listView, HWND notifyTarget, UINT notifyMessage);
    void Stop() noexcept;

    bool active() const noexcept { return hook_ != nullptr; }

private:
    static void CALLBACK WinEventProc(
        HWINEVENTHOOK hook,
        DWORD event,
        HWND hwnd,
        LONG idObject,
        LONG idChild,
        DWORD idEventThread,
        DWORD eventTime
    );

    HWINEVENTHOOK hook_ = nullptr;
    HWND listView_ = nullptr;
    HWND notifyTarget_ = nullptr;
    UINT notifyMessage_ = 0;

    static WinEventWatcher* s_instance_;
};

} // namespace voidshell
