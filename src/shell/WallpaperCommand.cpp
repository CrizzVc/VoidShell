#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/module.h>
#include <wrl/implements.h>
#include <strsafe.h>

using namespace Microsoft::WRL;
static HMODULE module;

BOOL WINAPI DllMain(HMODULE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) module = instance;
    return TRUE;
}

class __declspec(uuid("90E422ED-D63C-48D8-9204-798F5854DE10")) WallpaperCommand final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand> {
public:
    STDMETHODIMP GetTitle(IShellItemArray*, LPWSTR* title) override {
        return SHStrDupW(L"VoidShell Wallpapers", title);
    }
    STDMETHODIMP GetIcon(IShellItemArray*, LPWSTR* icon) override {
        return SHStrDupW(L"imageres.dll,-67", icon);
    }
    STDMETHODIMP GetToolTip(IShellItemArray*, LPWSTR* tip) override {
        *tip = nullptr;
        return E_NOTIMPL;
    }
    STDMETHODIMP GetCanonicalName(GUID* name) override {
        *name = __uuidof(WallpaperCommand);
        return S_OK;
    }
    STDMETHODIMP GetState(IShellItemArray*, BOOL, EXPCMDSTATE* state) override {
        *state = ECS_ENABLED;
        return S_OK;
    }
    STDMETHODIMP Invoke(IShellItemArray*, IBindCtx*) override {
        wchar_t exe[MAX_PATH]{};
        DWORD n = GetModuleFileNameW(module, exe, MAX_PATH);
        if (!n || n >= MAX_PATH || !PathRemoveFileSpecW(exe) || !PathAppendW(exe, L"VoidShell.exe"))
            return HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
        wchar_t command[MAX_PATH+32]{};
        StringCchPrintfW(command, ARRAYSIZE(command), L"\"%s\" --wallpapers", exe);
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe, command, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return S_OK;
    }
    STDMETHODIMP GetFlags(EXPCMDFLAGS* flags) override {
        *flags = ECF_DEFAULT;
        return S_OK;
    }
    STDMETHODIMP EnumSubCommands(IEnumExplorerCommand** commands) override {
        *commands = nullptr;
        return E_NOTIMPL;
    }
};
CoCreatableClass(WallpaperCommand);

STDAPI DllGetClassObject(REFCLSID id, REFIID iid, void** object) {
    return Module<InProc>::GetModule().GetClassObject(id, iid, object);
}

STDAPI DllCanUnloadNow() {
    return Module<InProc>::GetModule().Terminate() ? S_OK : S_FALSE;
}
