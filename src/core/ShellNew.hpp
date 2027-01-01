#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>

namespace voidshell::shellnew {
inline constexpr UINT openWallpapers = WM_APP + 44;
inline constexpr UINT openPicker = WM_APP + 43;
inline constexpr wchar_t extension[] = L"Software\\Classes\\.voidwidget";
inline constexpr wchar_t type[] = L"Software\\Classes\\VoidShell.Widget";
inline constexpr wchar_t verb[] = L"Software\\Classes\\VoidShell.Widget\\shell\\open\\command";
inline constexpr wchar_t menu[] = L"Software\\Classes\\.voidwidget\\ShellNew";

inline std::wstring read(const wchar_t* path, const wchar_t* name = nullptr) {
    wchar_t value[2048]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,path,name,RRF_RT_REG_SZ,nullptr,value,&bytes) != ERROR_SUCCESS) return {};
    return value;
}

inline bool enabled() {
    return read(extension)==L"VoidShell.Widget" && !read(menu,L"Command").empty();
}

inline bool configure(bool enable) {
    if (!enable) {
        if (!enabled()) return true;
        // Only remove our values. Nonempty keys are left intact.
        if (RegDeleteKeyValueW(HKEY_CURRENT_USER,menu,L"Command") != ERROR_SUCCESS) return false;
        RegDeleteKeyW(HKEY_CURRENT_USER,menu);
        RegDeleteKeyValueW(HKEY_CURRENT_USER,extension,nullptr);
        RegDeleteKeyW(HKEY_CURRENT_USER,extension);
        if (read(type)==L"VoidShell widget") {
            RegDeleteKeyValueW(HKEY_CURRENT_USER,verb,nullptr);
            RegDeleteKeyW(HKEY_CURRENT_USER,verb);
            RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\Classes\\VoidShell.Widget\\shell\\open");
            RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\Classes\\VoidShell.Widget\\shell");
            RegDeleteKeyValueW(HKEY_CURRENT_USER,type,nullptr);
            RegDeleteKeyW(HKEY_CURRENT_USER,type);
        }
    } else {
        wchar_t exe[MAX_PATH]{};
        DWORD len=GetModuleFileNameW(nullptr,exe,MAX_PATH);
        if (!len || len>=MAX_PATH) return false;
        const auto existing=read(extension);
        if (!existing.empty() && existing!=L"VoidShell.Widget") return false;
        auto write=[](const wchar_t* key,const wchar_t* name,const std::wstring& value) {
            return RegSetKeyValueW(HKEY_CURRENT_USER,key,name,REG_SZ,value.c_str(),
                DWORD((value.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
        };
        std::wstring command=std::wstring(L"\"")+exe+L"\" --new-widget";
        if (!write(type,nullptr,L"VoidShell widget") ||
            !write(verb,nullptr,command) ||
            !write(extension,nullptr,L"VoidShell.Widget") ||
            !write(menu,L"Command",command)) return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
    return enabled()==enable;
}
} // namespace voidshell::shellnew
