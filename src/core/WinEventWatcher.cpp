#include "core/WinEventWatcher.hpp"

namespace voidshell {

WinEventWatcher* WinEventWatcher::s_instance_ = nullptr;

WinEventWatcher::~WinEventWatcher() {
    Stop();
}

bool WinEventWatcher::Start(DWORD explorerPid, HWND listView, HWND notifyTarget, UINT notifyMessage) {
    Stop();

    if (explorerPid == 0 || listView == nullptr || notifyTarget == nullptr || notifyMessage == 0) {
        return false;
    }

    listView_ = listView;
    notifyTarget_ = notifyTarget;
    notifyMessage_ = notifyMessage;
    s_instance_ = this;

    hook_ = ::SetWinEventHook(
        EVENT_OBJECT_LOCATIONCHANGE,
        EVENT_OBJECT_LOCATIONCHANGE,
        nullptr,
        &WinEventWatcher::WinEventProc,
        explorerPid,
        0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS
    );

    if (hook_ == nullptr) {
        Stop();
        return false;
    }

    return true;
}

void WinEventWatcher::Stop() noexcept {
    if (hook_ != nullptr) {
        ::UnhookWinEvent(hook_);
        hook_ = nullptr;
    }
    if (s_instance_ == this) {
        s_instance_ = nullptr;
    }
    listView_ = nullptr;
    notifyTarget_ = nullptr;
    notifyMessage_ = 0;
}

void CALLBACK WinEventWatcher::WinEventProc(
    HWINEVENTHOOK /*hook*/,
    DWORD event,
    HWND hwnd,
    LONG idObject,
    LONG idChild,
    DWORD /*idEventThread*/,
    DWORD /*eventTime*/
) {
    if (event != EVENT_OBJECT_LOCATIONCHANGE || s_instance_ == nullptr) {
        return;
    }
    if (hwnd != s_instance_->listView_) {
        return;
    }
    // OBJID_CLIENT covers both the list view itself and individual icon child items moving inside it.
    if (idObject != OBJID_CLIENT) {
        return;
    }

    ::PostMessageW(
        s_instance_->notifyTarget_,
        s_instance_->notifyMessage_,
        static_cast<WPARAM>(idChild),
        reinterpret_cast<LPARAM>(hwnd)
    );
}

} // namespace voidshell
