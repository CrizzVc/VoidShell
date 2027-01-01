#include <windows.h>

#include <cstdio>
#include <string>

#include "app/VoidShellApp.hpp"
#include "core/ShellNew.hpp"
#include "core/DesktopHost.hpp"
#include "core/IconGridManager.hpp"

namespace {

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

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR lpCmdLine, int /*nCmdShow*/) {
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (lpCmdLine != nullptr && ::wcsstr(lpCmdLine, L"--diagnose") != nullptr) {
        return RunDiagnostics();
    }

    const std::wstring args = lpCmdLine ? lpCmdLine : L"";
    if (args == L"--enable-shell-new") return voidshell::shellnew::configure(true) ? 0 : 1;
    if (args == L"--disable-shell-new") return voidshell::shellnew::configure(false) ? 0 : 1;
    const bool wallpapers = args == L"--wallpapers";
    const bool pick = wallpapers || args == L"--new-widget";
    POINT anchor{};
    if (pick) GetCursorPos(&anchor);

    // Prevent launching duplicate tray instances.
    HANDLE mutex = ::CreateMutexW(nullptr, TRUE, L"Local\\VoidShell_SingleInstance_Mutex");
    if (mutex != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS) {
        ::CloseHandle(mutex);
        if (pick) {
            for (int i=0;i<50;++i) {
                if (HWND host=FindWindowW(L"VoidShell_HostWindow",L"VoidShell Host")) {
                    DWORD pid{};
                    GetWindowThreadProcessId(host,&pid);
                    AllowSetForegroundWindow(pid);
                    DWORD_PTR handled{};
                    return SendMessageTimeoutW(host,wallpapers ? voidshell::shellnew::openWallpapers : voidshell::shellnew::openPicker,anchor.x,anchor.y,
                        SMTO_ABORTIFHUNG|SMTO_BLOCK,5000,&handled) && handled ? 0 : 1;
                }
                Sleep(50);
            }
            return 1;
        }
        return 0;
    }

    voidshell::VoidShellApp app(hInstance);
    int exitCode = 1;
    if (app.Initialize(pick)) {
        if (pick) app.OpenPicker(anchor, wallpapers);
        exitCode = app.Run();
    }

    if (mutex != nullptr) {
        ::ReleaseMutex(mutex);
        ::CloseHandle(mutex);
    }
    return exitCode;
}
