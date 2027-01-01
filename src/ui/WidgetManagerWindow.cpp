#include "ui/WidgetManagerWindow.hpp"
#include "widgets/Cards.hpp"

#include <commdlg.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>

#include "core/ConfigStore.hpp"
#include "core/ShellNew.hpp"
#include "ui/ColorPickerDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <span>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>

namespace voidshell {

namespace {

constexpr float kLogicalWidth = 1136.f;
constexpr float kLogicalHeight = 760.f;
constexpr float kTopNavHeight = 72.f;
constexpr UINT32 kSurface = 0x25262D, kHover = 0x30323C, kLine = 0x3B3D47;
constexpr UINT32 kText = 0xF4F4FA, kMuted = 0xB5B7C6, kAccent = 0xB7BEFF;
constexpr float kPi = 3.14159265358979323846f;
constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmSystemBackdropType = 38;
constexpr DWORD kDwmSbtTransientWindow = 3; // Acrylic frosted glass

void EnableWindowFrostedGlass(HWND hwnd, bool quick) {
    if (hwnd == nullptr) {
        return;
    }
    const MARGINS margins{ -1, -1, -1, -1 };
    ::DwmExtendFrameIntoClientArea(hwnd, &margins);

    const BOOL darkMode = TRUE;
    ::DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &darkMode, sizeof(darkMode));

    const DWORD backdrop = kDwmSbtTransientWindow;
    if (!quick && SUCCEEDED(::DwmSetWindowAttribute(hwnd, kDwmSystemBackdropType, &backdrop, sizeof(backdrop)))) {
        return;
    }

    // Prefer live blur without the additional acrylic tint on the fullscreen picker.
    struct AccentPolicy {
        int accentState;
        int accentFlags;
        DWORD gradientColor;
        int animationId;
    };
    struct WindowCompositionAttribData {
        int attrib;
        PVOID pvData;
        SIZE_T cbData;
    };
    using SetWindowCompositionAttributeFn = BOOL(WINAPI*)(HWND, WindowCompositionAttribData*);
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<SetWindowCompositionAttributeFn>(
            ::GetProcAddress(user32, "SetWindowCompositionAttribute"));
        if (fn != nullptr) {
            AccentPolicy policy{ 3 /*ACCENT_ENABLE_BLURBEHIND*/, 0, 0, 0 };
            WindowCompositionAttribData data{ 19 /*WCA_ACCENT_POLICY*/, &policy, sizeof(policy) };
            if (fn(hwnd, &data)) return;
        }
    }
    if (quick) ::DwmSetWindowAttribute(hwnd,kDwmSystemBackdropType,&backdrop,sizeof(backdrop));
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::wstring ToLowerCopy(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

bool IsSupportedWallpaperExt(const std::filesystem::path& p) {
    const std::wstring ext = ToLowerCopy(p.extension().wstring());
    return ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".bmp";
}

std::wstring BuildWallpaperTitle(const std::filesystem::path& p, bool isCurrent, bool isCustom) {
    std::wstring stem = p.stem().wstring();
    const std::wstring lower = ToLowerCopy(stem);
    if (lower == L"img0" || lower.rfind(L"img0_", 0) == 0) {
        return L"Windows Bloom";
    }
    if (lower == L"img19" || lower.rfind(L"img19_", 0) == 0) {
        return L"Windows Dark Bloom";
    }
    if (stem.rfind(L"TranscodedWallpaper", 0) == 0 && isCurrent) {
        return L"Fondo actual de Windows";
    }
    if (isCustom && !stem.empty()) {
        return stem;
    }
    const std::wstring parent = p.parent_path().filename().wstring();
    if (!parent.empty() && ToLowerCopy(parent) != L"windows" && ToLowerCopy(parent) != L"cachedfiles") {
        return parent + L" · " + stem;
    }
    return stem.empty() ? L"Fondo de pantalla" : stem;
}

Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeTextFmt(
    IDWriteFactory* dwrite,
    const wchar_t* family,
    DWRITE_FONT_WEIGHT weight,
    float size,
    DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
    bool noWrap = true
) {
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    if (dwrite == nullptr) {
        return fmt;
    }
    if (SUCCEEDED(dwrite->CreateTextFormat(
            family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size, L"", fmt.GetAddressOf()))) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        if (noWrap) {
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(fmt.Get(), ellipsis.GetAddressOf()))) {
                DWRITE_TRIMMING trimming{};
                trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                fmt->SetTrimming(&trimming, ellipsis.Get());
            }
        }
    }
    return fmt;
}

void DrawTextStr(
    ID2D1RenderTarget* rt,
    const std::wstring& text,
    IDWriteTextFormat* fmt,
    const D2D1_RECT_F& rect,
    ID2D1Brush* brush
) {
    if (fmt && brush && !text.empty()) {
        rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
}

struct SizePreset {
    int cols;
    int rows;
    const wchar_t* label;
};

constexpr SizePreset kClockSizePresets[] = {
    { 3, 1, L"3×1" },
    { 2, 2, L"2×2" },
    { 3, 2, L"3×2" },
    { 4, 2, L"4×2" }
};

constexpr SizePreset kClockXlSizePresets[] = {
    { 3, 1, L"3×1" },
    { 2, 2, L"2×2" },
    { 3, 2, L"3×2" },
    { 4, 2, L"4×2" },
    { 6, 2, L"6×2" }
};

constexpr SizePreset kMusicSizePresets[] = {
    { 5, 1, L"5×1" },
    { 3, 2, L"3×2" },
    { 4, 2, L"4×2" },
    { 5, 2, L"5×2" },
    { 6, 2, L"6×2" }
};

constexpr SizePreset kCalendarSizePresets[] = {
    { 4, 3, L"4×3" },
    { 5, 4, L"5×4" },
    { 6, 4, L"6×4" }
};

std::span<const SizePreset> SizeOptions(const ClockConfig& cfg) {
    static constexpr SizePreset volumeSizes[] = {
        {1,2,L"1×2"}, {1,3,L"1×3"}, {2,1,L"2×1"}, {3,1,L"3×1"}
    };
    if (cfg.kind == WidgetKind::Clock && cfg.style == ClockStyle::Volume) return volumeSizes;
    if (cfg.kind == WidgetKind::Calendar) return kCalendarSizePresets;
    if (cfg.kind == WidgetKind::Music) return kMusicSizePresets;
    if (cfg.style == ClockStyle::SplitXL) return kClockXlSizePresets;
    if (cfg.style == ClockStyle::Batteries) return std::span{kClockSizePresets}.last<2>();
    return kClockSizePresets;
}

struct SnapOption {
    ClockSnapPreset preset;
    const wchar_t* label;
};

constexpr SnapOption kSnapOptions[] = {
    { ClockSnapPreset::TopRight,    L"Sup. der." },
    { ClockSnapPreset::TopLeft,     L"Sup. izq." },
    { ClockSnapPreset::BottomRight, L"Inf. der." }
};



struct DesktopNamePrompt {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    HWND btnOk = nullptr;
    HWND btnCancel = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH inputBrush = nullptr;
    HFONT titleFont = nullptr;
    HFONT bodyFont = nullptr;
    HFONT boldFont = nullptr;
    float scale = 1.0f;
    bool editFocused = true;
    bool showError = false;
    bool done = false;
    bool accepted = false;
    std::wstring name;
};

int PromptPx(const DesktopNamePrompt* p, int dip) noexcept {
    return static_cast<int>(std::lround(static_cast<float>(dip) * (p ? p->scale : 1.0f)));
}

LRESULT CALLBACK DesktopNamePromptProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* prompt = reinterpret_cast<DesktopNamePrompt*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        prompt = static_cast<DesktopNamePrompt*>(create->lpCreateParams);
        prompt->hwnd = hwnd;
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(prompt));
    }

    if (prompt == nullptr) {
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    auto makeFont = [&](int ptSize, int weight) -> HFONT {
        return ::CreateFontW(
            -PromptPx(prompt, ptSize), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI"
        );
    };

    switch (msg) {
    case WM_CREATE: {
        const BOOL dark = FALSE;
        ::DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));

        prompt->bgBrush = ::CreateSolidBrush(RGB(186, 199, 212));    // Cool misty slate-gray
        prompt->inputBrush = ::CreateSolidBrush(RGB(244, 247, 251)); // Crisp frosted white
        prompt->titleFont = makeFont(17, FW_SEMIBOLD);
        prompt->bodyFont = makeFont(14, FW_NORMAL);
        prompt->boldFont = makeFont(13, FW_SEMIBOLD);

        prompt->edit = ::CreateWindowExW(
            0, L"EDIT", L"Mi escritorio",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            PromptPx(prompt, 34), PromptPx(prompt, 88),
            PromptPx(prompt, 332), PromptPx(prompt, 22),
            hwnd, reinterpret_cast<HMENU>(100), nullptr, nullptr
        );
        ::SendMessageW(prompt->edit, WM_SETFONT, reinterpret_cast<WPARAM>(prompt->bodyFont), TRUE);

        prompt->btnCancel = ::CreateWindowExW(
            0, L"BUTTON", L"Cancelar",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            PromptPx(prompt, 194), PromptPx(prompt, 146),
            PromptPx(prompt, 92), PromptPx(prompt, 34),
            hwnd, reinterpret_cast<HMENU>(IDCANCEL), nullptr, nullptr
        );
        prompt->btnOk = ::CreateWindowExW(
            0, L"BUTTON", L"Guardar",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | BS_DEFPUSHBUTTON,
            PromptPx(prompt, 296), PromptPx(prompt, 146),
            PromptPx(prompt, 92), PromptPx(prompt, 34),
            hwnd, reinterpret_cast<HMENU>(IDOK), nullptr, nullptr
        );
        ::SendMessageW(prompt->edit, EM_SETSEL, 0, -1);
        ::SetFocus(prompt->edit);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = ::BeginPaint(hwnd, &ps);
        RECT client{};
        ::GetClientRect(hwnd, &client);
        ::FillRect(dc, &client, prompt->bgBrush);
        ::SetBkMode(dc, TRANSPARENT);

        // Header title + subtitle
        HGDIOBJ oldFont = ::SelectObject(dc, prompt->titleFont);
        ::SetTextColor(dc, RGB(17, 22, 30));
        RECT titleRc{ PromptPx(prompt, 24), PromptPx(prompt, 20), client.right - PromptPx(prompt, 24), PromptPx(prompt, 46) };
        ::DrawTextW(dc, L"Guardar diseño", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        ::SelectObject(dc, prompt->boldFont);
        ::SetTextColor(dc, RGB(54, 68, 86));
        RECT subRc{ PromptPx(prompt, 24), PromptPx(prompt, 50), client.right - PromptPx(prompt, 24), PromptPx(prompt, 70) };
        ::DrawTextW(dc, L"Nombre del preset:", -1, &subRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Rounded white input container around the EDIT control
        const COLORREF borderCol = prompt->showError
            ? RGB(205, 48, 68)
            : (prompt->editFocused ? RGB(17, 22, 30) : RGB(140, 156, 174));
        HPEN pen = ::CreatePen(PS_SOLID, PromptPx(prompt, prompt->editFocused ? 2 : 1), borderCol);
        HGDIOBJ oldPen = ::SelectObject(dc, pen);
        HGDIOBJ oldBrush = ::SelectObject(dc, prompt->inputBrush);
        const int r = PromptPx(prompt, 12);
        ::RoundRect(dc, PromptPx(prompt, 24), PromptPx(prompt, 78), client.right - PromptPx(prompt, 24), PromptPx(prompt, 120), r, r);
        ::SelectObject(dc, oldBrush);
        ::SelectObject(dc, oldPen);
        ::DeleteObject(pen);

        if (prompt->showError) {
            ::SelectObject(dc, prompt->boldFont);
            ::SetTextColor(dc, RGB(185, 28, 48));
            RECT errRc{ PromptPx(prompt, 24), PromptPx(prompt, 124), client.right - PromptPx(prompt, 24), PromptPx(prompt, 142) };
            ::DrawTextW(dc, L"Escribe un nombre para guardar el preset.", -1, &errRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }

        ::SelectObject(dc, oldFont);
        ::EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        ::SetTextColor(dc, RGB(17, 22, 30));
        ::SetBkColor(dc, RGB(244, 247, 251));
        return reinterpret_cast<LRESULT>(prompt->inputBrush);
    }

    case WM_SETCURSOR: {
        HWND target = reinterpret_cast<HWND>(wParam);
        if (target == prompt->btnOk || target == prompt->btnCancel) {
            ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM: {
        const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (dis == nullptr || (dis->CtlID != IDOK && dis->CtlID != IDCANCEL)) {
            break;
        }
        const bool isPrimary = (dis->CtlID == IDOK);
        const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        const bool focused = (dis->itemState & ODS_FOCUS) != 0;

        ::FillRect(dis->hDC, &dis->rcItem, prompt->bgBrush);

        const COLORREF fillCol = isPrimary
            ? (pressed ? RGB(34, 42, 56) : RGB(17, 22, 30))
            : (pressed ? RGB(214, 224, 235) : RGB(236, 241, 247));
        const COLORREF borderCol = isPrimary
            ? (focused ? RGB(74, 107, 138) : RGB(17, 22, 30))
            : (focused ? RGB(17, 22, 30) : RGB(110, 126, 144));
        const COLORREF textCol = isPrimary ? RGB(255, 255, 255) : RGB(17, 22, 30);

        HBRUSH btnBrush = ::CreateSolidBrush(fillCol);
        HPEN btnPen = ::CreatePen(PS_SOLID, 1, borderCol);
        HGDIOBJ oldBrush = ::SelectObject(dis->hDC, btnBrush);
        HGDIOBJ oldPen = ::SelectObject(dis->hDC, btnPen);
        HGDIOBJ oldFont = ::SelectObject(dis->hDC, prompt->boldFont);

        const int rad = PromptPx(prompt, 16);
        ::RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, rad, rad);

        ::SetBkMode(dis->hDC, TRANSPARENT);
        ::SetTextColor(dis->hDC, textCol);
        RECT tr = dis->rcItem;
        ::DrawTextW(dis->hDC, isPrimary ? L"Guardar" : L"Cancelar", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        ::SelectObject(dis->hDC, oldFont);
        ::SelectObject(dis->hDC, oldPen);
        ::SelectObject(dis->hDC, oldBrush);
        ::DeleteObject(btnPen);
        ::DeleteObject(btnBrush);
        return TRUE;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == 100 && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
            prompt->editFocused = (HIWORD(wParam) == EN_SETFOCUS);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (LOWORD(wParam) == 100 && HIWORD(wParam) == EN_CHANGE && prompt->showError) {
            prompt->showError = false;
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            if (LOWORD(wParam) == IDOK) {
                const int length = ::GetWindowTextLengthW(prompt->edit);
                prompt->name.resize(static_cast<std::size_t>(std::max(0, length)) + 1);
                if (length > 0) {
                    ::GetWindowTextW(prompt->edit, prompt->name.data(), length + 1);
                }
                prompt->name.resize(static_cast<std::size_t>(std::max(0, length)));
                while (!prompt->name.empty() && std::iswspace(prompt->name.front())) prompt->name.erase(prompt->name.begin());
                while (!prompt->name.empty() && std::iswspace(prompt->name.back())) prompt->name.pop_back();
                if (prompt->name.empty()) {
                    prompt->showError = true;
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    ::SetFocus(prompt->edit);
                    return 0;
                }
                prompt->accepted = true;
            }
            prompt->done = true;
            ::DestroyWindow(hwnd);
            return 0;
        }
        break;

    case WM_CLOSE:
        prompt->done = true;
        ::DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (prompt->bgBrush) { ::DeleteObject(prompt->bgBrush); prompt->bgBrush = nullptr; }
        if (prompt->inputBrush) { ::DeleteObject(prompt->inputBrush); prompt->inputBrush = nullptr; }
        if (prompt->titleFont) { ::DeleteObject(prompt->titleFont); prompt->titleFont = nullptr; }
        if (prompt->bodyFont) { ::DeleteObject(prompt->bodyFont); prompt->bodyFont = nullptr; }
        if (prompt->boldFont) { ::DeleteObject(prompt->boldFont); prompt->boldFont = nullptr; }
        prompt->done = true;
        return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool PromptDesktopName(HWND owner, std::wstring& name) {
    static const wchar_t className[] = L"VoidShell_DesktopNamePrompt";
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DesktopNamePromptProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = className;
        registered = ::RegisterClassExW(&wc) != 0 || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    if (!registered) {
        return false;
    }

    const UINT dpi = owner ? ::GetDpiForWindow(owner) : ::GetDpiForSystem();
    const float scale = static_cast<float>(std::max<UINT>(96, dpi)) / 96.0f;

    DesktopNamePrompt prompt{};
    prompt.scale = scale;

    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    RECT rect{ 0, 0, PromptPx(&prompt, 412), PromptPx(&prompt, 200) };
    ::AdjustWindowRectExForDpi(&rect, style, FALSE, WS_EX_DLGMODALFRAME, dpi);
    const int winW = rect.right - rect.left;
    const int winH = rect.bottom - rect.top;

    int posX = CW_USEDEFAULT;
    int posY = CW_USEDEFAULT;
    RECT ownerRect{};
    if (owner && ::GetWindowRect(owner, &ownerRect)) {
        posX = ownerRect.left + ((ownerRect.right - ownerRect.left) - winW) / 2;
        posY = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - winH) / 2;
    }

    HWND hwnd = ::CreateWindowExW(WS_EX_DLGMODALFRAME, className, L"Guardar diseño",
        style, posX, posY, winW, winH,
        owner, nullptr, ::GetModuleHandleW(nullptr), &prompt);
    if (hwnd == nullptr) {
        return false;
    }
    if (owner != nullptr) {
        ::EnableWindow(owner, FALSE);
    }
    ::ShowWindow(hwnd, SW_SHOW);
    ::UpdateWindow(hwnd);
    MSG msg{};
    while (!prompt.done) {
        const BOOL result = ::GetMessageW(&msg, nullptr, 0, 0);
        if (result <= 0) {
            prompt.done = true;
            break;
        }
        if (!::IsDialogMessageW(hwnd, &msg)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }
    if (::IsWindow(hwnd)) {
        ::DestroyWindow(hwnd);
    }
    if (owner != nullptr) {
        ::EnableWindow(owner, TRUE);
        ::SetForegroundWindow(owner);
    }
    if (prompt.accepted) {
        name = std::move(prompt.name);
    }
    return prompt.accepted;
}

bool PickDesktopArchiveToExport(HWND owner, const std::wstring& name, std::wstring& path) {
    std::vector<wchar_t> filename(32768, L'\0');
    const std::wstring initial = name + L".rar";
    std::copy(initial.begin(), initial.end(), filename.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Archivo RAR (*.rar)\0*.rar\0\0";
    dialog.lpstrFile = filename.data();
    dialog.nMaxFile = static_cast<DWORD>(filename.size());
    dialog.lpstrDefExt = L"rar";
    dialog.lpstrTitle = L"Exportar diseño";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (!::GetSaveFileNameW(&dialog)) {
        return false;
    }
    path = filename.data();
    return true;
}

bool PickDesktopArchiveToImport(HWND owner, std::wstring& path) {
    std::vector<wchar_t> filename(32768, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Archivo RAR (*.rar)\0*.rar\0Todos los archivos (*.*)\0*.*\0\0";
    dialog.lpstrFile = filename.data();
    dialog.nMaxFile = static_cast<DWORD>(filename.size());
    dialog.lpstrTitle = L"Importar diseño";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!::GetOpenFileNameW(&dialog)) {
        return false;
    }
    path = filename.data();
    return true;
}

} // namespace

WidgetManagerWindow::WidgetManagerWindow(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, Callbacks callbacks)
    : d2dFactory_(d2dFactory), dwriteFactory_(dwriteFactory), callbacks_(std::move(callbacks)) {}

WidgetManagerWindow::~WidgetManagerWindow() {
    Destroy();
}

bool WidgetManagerWindow::Create(HINSTANCE hInstance, bool picker) {
    quick_ = picker;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &WidgetManagerWindow::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = quick_ ? L"VoidShell_QuickPicker" : L"VoidShell_ManagerWindow";

    if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const UINT dpi = ::GetDpiForSystem();
    const float scale = static_cast<float>(dpi) / 96.0f;

    RECT wr{ 0, 0, static_cast<LONG>(kLogicalWidth * scale), static_cast<LONG>(kLogicalHeight * scale) };
    const DWORD kStyle = quick_ ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    ::AdjustWindowRectExForDpi(&wr, kStyle, FALSE, 0, dpi);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    const int winW = std::min(wr.right-wr.left, work.right-work.left);
    const int winH = std::min(wr.bottom-wr.top, work.bottom-work.top);
    const int posX = work.left + (work.right-work.left-winW)/2;
    const int posY = work.top + (work.bottom-work.top-winH)/2;

    hwnd_ = ::CreateWindowExW(
        quick_ ? WS_EX_TOOLWINDOW : 0,
        wc.lpszClassName,
        quick_ ? L"Nuevo widget" : L"VoidShell",
        kStyle,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance, this
    );

    if (hwnd_ == nullptr) {
        return false;
    }

    EnableWindowFrostedGlass(hwnd_,quick_);
    return true;
}

void WidgetManagerWindow::Destroy() noexcept {
    ReleaseRenderTarget();
    if (hwnd_ != nullptr) {
        ::KillTimer(hwnd_, kPreviewTimerId);
        ::KillTimer(hwnd_, kSlideTimerId);
        ::KillTimer(hwnd_, kPickerAnimationTimer);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void WidgetManagerWindow::SetPage(Page page) {
    if (page_ != page) {
        page_ = page;
        scrollY_ = 0.0f;
        maxScrollY_ = 0.0f;
        hoveredKind_ = HitKind::None;
        hoveredId_ = 0;
        hoveredValue_ = 0;
        draggingOpacity_ = false;
        draggingSlider_ = HitKind::None;

        if (hwnd_ != nullptr && IsVisible()) {
            if (page_ == Page::Home || page_ == Page::ActiveWidgets || page_ == Page::EditWidget) {
                ::SetTimer(hwnd_, kPreviewTimerId, 1000, nullptr);
            } else {
                ::KillTimer(hwnd_, kPreviewTimerId);
            }
        }
    }
}

namespace {
struct PickerEntry {
    const wchar_t* label;
    const wchar_t* icon;
    WidgetKind kind;
    ClockStyle style = ClockStyle::Minimal;
};
constexpr PickerEntry kPicker[] = {
    {L"Reloj", L"\uE823", WidgetKind::Clock},
    {L"Música", L"\uE8D6", WidgetKind::Music},
    {L"Clima", L"\uE706", WidgetKind::Clock, ClockStyle::Weather},
    {L"Sistema", L"\uE9D9", WidgetKind::Clock, ClockStyle::Batteries},
    {L"Volumen", L"\uE767", WidgetKind::Clock, ClockStyle::Volume},
    {L"Calendario", L"\uE787", WidgetKind::Calendar},
    {L"Imagen", L"\uEB9F", WidgetKind::Image},
    {L"Acceso directo", L"\uE8A7", WidgetKind::App}
};
constexpr int kPickerCount = static_cast<int>(std::size(kPicker));

ClockConfig PickerConfig(int row, const int (&variant)[2]) {
    const auto& entry = kPicker[row];
    if (entry.kind == WidgetKind::App || entry.kind == WidgetKind::Image) {
        ClockConfig cfg{};
        cfg.kind = entry.kind;
        cfg.gridRows = cfg.gridCols = entry.kind == WidgetKind::App ? 1 : 2;
        return cfg;
    }
    return NewPanelConfig(0,entry.kind,row==0 ? static_cast<ClockStyle>(variant[0]) : entry.style,
        row==1 ? static_cast<MusicStyle>(variant[1]) : MusicStyle::ClassicDark);
}
}

void WidgetManagerWindow::ShowPicker(POINT anchor, std::uint32_t editId, bool wallpapers) {
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST),&monitor)) return;
    auto r=monitor.rcMonitor;
    wallpaperPicker_ = wallpapers;
    selectedId_=editId;
    SetPage(editId ? Page::EditWidget : Page::Home);
    if (wallpapers) {
        wallpaperFirst_ = 0;
        ReloadWallpapers();
    }
    SetWindowTextW(hwnd_,wallpapers ? L"VoidShell Wallpapers" : editId ? L"Editar widget" : L"Nuevo widget");
    focusRow_=0;
    hoveredKind_=HitKind::None;
    KillTimer(hwnd_,kPickerAnimationTimer);
    pickerStarted_=0;
    BOOL animations=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    SetWindowPos(hwnd_,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE);
    if (animations && SetTimer(hwnd_,kPickerAnimationTimer,16,nullptr))
        pickerStarted_=GetTickCount64();
    ShowWindow(hwnd_,SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    SetTimer(hwnd_,kPreviewTimerId,1000,nullptr);
    Render();
}

void WidgetManagerWindow::ReloadWallpapers() {
    LoadWallpaperFolder();
    RefreshWallpapers(false);
    if (IsVisible()) Render();
}

void WidgetManagerWindow::FocusWallpaper(int index) {
    if (wallpapers_.empty()) return;
    index = std::clamp(index, 0, int(wallpapers_.size()) - 1);
    if (index == wallpaperIndex_) return;
    wallpaperIndex_ = index;
    Render();
}

void WidgetManagerWindow::ConfirmWallpaper() {
    if (!wallpapers_.empty() && GetPreviewImageBitmap(rt_.Get(), wallpapers_[wallpaperIndex_].path)
        && ApplySelectedWallpaper()) Hide();
}

void WidgetManagerWindow::FocusRow(int index) {
    focusRow_=(index+kPickerCount)%kPickerCount;
    Render();
}

void WidgetManagerWindow::CycleVariant(int delta) {
    if (focusRow_>1) return;
    const int count=focusRow_==0 ? 6 : 4;
    int& value=variant_[focusRow_];
    value=(value+delta+count)%count;
    Render();
}

void WidgetManagerWindow::PickWidget() {
    if (pickingFile_) return;
    const auto cfg=PickerConfig(focusRow_,variant_);
    std::uint32_t id=0;
    if (cfg.kind==WidgetKind::Image || cfg.kind==WidgetKind::App) {
        pickingFile_=true;
        std::wstring path;
        bool image=cfg.kind==WidgetKind::Image;
        bool ok=image ? ImageWidget::PickImagePath(hwnd_,path) : AppWidget::PickShortcutPath(hwnd_,path);
        pickingFile_=false;
        if (!ok) return;
        id=image ? callbacks_.onAddImageWidget(path) : callbacks_.onAddAppWidget(path);
    } else {
        id=callbacks_.onAddWidget(cfg.kind,cfg.style,cfg.musicStyle);
    }
    if (id) Hide();
}

void WidgetManagerWindow::DrawWallpaperPicker(float w, float h, float offset) {
    using namespace D2D1;
    auto rt = rt_.Get();
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> ink;
    if (FAILED(rt->CreateSolidColorBrush(ColorF(kText), &ink))) return;
    auto color = [&](UINT32 rgb, float opacity = 1.f) {
        ink->SetColor(ColorF(rgb, opacity));
        return ink.Get();
    };
    auto title = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 24);
    auto label = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 16);
    auto hint = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 13);
    auto button = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto icon = MakeTextFmt(dwriteFactory_, L"Segoe MDL2 Assets", DWRITE_FONT_WEIGHT_NORMAL, 16, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float width = std::min(1216.f, w*.88f);
    const float left = (w-width)/2, right = left+width;
    const float list = right-width*.31f, end = list-width*.055f;
    const float height = std::min(h*.82f, (end-left)*.5625f+128);
    const float top = (h-height)/2+offset, bottom = top+height;
    pickerBounds_ = RectF(left-16, top-16, right+16, bottom+16);
    DrawTextStr(rt, L"VoidShell Wallpapers", title.Get(), RectF(left,top,end,top+42), color(kText));
    DrawTextStr(rt, L"Fondos de pantalla", label.Get(), RectF(list,top,right-42,top+42), color(kText));
    auto action = [&](HitKind kind, D2D1_RECT_F r, const wchar_t* text, bool primary = false) {
        bool hot = hoveredKind_ == kind;
        rt->FillRoundedRectangle(RoundedRect(r, 10, 10), color(kText, primary ? (hot ? .85f : 1.f) : (hot ? .21f : .10f)));
        DrawTextStr(rt, text, kind == HitKind::PickerClose ? icon.Get() : button.Get(), r, color(primary ? 0x151519 : kText));
        hitRegions_.push_back({r,kind,0,0});
    };
    action(HitKind::PickerClose, RectF(right-38,top+2,right,top+40), L"\uE711");
    action(HitKind::WallpaperPickFolder, RectF(list,bottom-42,right,bottom), L"Elegir carpeta");

    const int count = int(wallpapers_.size());
    const float y = top+60, base = bottom-62;
    auto box = RectF(left,y,end,base);
    rt->FillRoundedRectangle(RoundedRect(box,12,12),color(0x000000,.26f));
    if (!count) {
        DrawTextStr(rt, L"Elige una carpeta con imágenes JPG, PNG o BMP", button.Get(), box, color(kText));
        DrawTextStr(rt, L"No hay fondos disponibles", hint.Get(), RectF(list,y,right,y+44), color(kMuted));
        return;
    }
    const auto& selected = wallpapers_[wallpaperIndex_];
    auto bitmap = GetPreviewImageBitmap(rt, selected.path);
    if (bitmap) {
        auto size = bitmap->GetSize();
        float scale = std::min((end-left)/size.width, (base-y)/size.height);
        float x = (end+left-size.width*scale)/2, py = (base+y-size.height*scale)/2;
        rt->DrawBitmap(bitmap, RectF(x,py,x+size.width*scale,py+size.height*scale));
        action(HitKind::WallpaperApply, RectF(end-142,bottom-42,end,bottom), L"Aplicar fondo", true);
    } else {
        DrawTextStr(rt, L"No se pudo abrir la imagen", button.Get(), box, color(kMuted));
    }
    DrawTextStr(rt, selected.title, label.Get(), RectF(left,bottom-43,end-152,bottom-19), color(kText));
    DrawTextStr(rt, std::to_wstring(wallpaperIndex_+1)+L" de "+std::to_wstring(count),
        hint.Get(), RectF(left,bottom-19,end-152,bottom), color(kMuted));

    wallpaperRows_ = std::max(1, int((base-y)/48));
    wallpaperFirst_ = std::clamp(wallpaperFirst_, std::max(0,wallpaperIndex_-wallpaperRows_+1),
        std::min(wallpaperIndex_,std::max(0,count-wallpaperRows_)));
    const float step = (base-y)/wallpaperRows_;
    for (int i=wallpaperFirst_; i<std::min(count,wallpaperFirst_+wallpaperRows_); ++i) {
        const float row = y+(i-wallpaperFirst_)*step;
        const auto r = RectF(list,row,right-9,row+step-4);
        const bool active = i == wallpaperIndex_;
        if (active) rt->FillRoundedRectangle(RoundedRect(r,10,10),color(kText));
        const auto fg = active ? 0x151519u : kText;
        DrawTextStr(rt,wallpapers_[i].title,label.Get(),RectF(list+16,row,right-45,r.bottom),color(fg));
        if (_wcsicmp(wallpapers_[i].path.c_str(),currentWallpaperPath_.c_str()) == 0)
            DrawTextStr(rt,L"\uE73E",icon.Get(),RectF(right-44,row,right-12,r.bottom),color(fg));
        hitRegions_.push_back({r,HitKind::WallpaperSelectIndex,0,i});
    }
    if (count > wallpaperRows_) {
        float unit = (base-y)/count;
        float pos = y+unit*wallpaperFirst_;
        rt->FillRoundedRectangle(RoundedRect(RectF(right-3,pos,right,pos+unit*wallpaperRows_),1.5f,1.5f),color(kText,.48f));
    }
}

void WidgetManagerWindow::DrawPicker(float w,float h,const ClockTimeSnapshot& time,const MediaSnapshot& media) {
    using namespace D2D1;
    auto rt=rt_.Get();
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> ink;
    if (FAILED(rt->CreateSolidColorBrush(ColorF(kText),&ink))) return;
    auto color=[&](UINT32 rgb,float alpha=1.f) {
        ink->SetColor(ColorF(rgb,alpha));
        return ink.Get();
    };
    auto title=MakeTextFmt(dwriteFactory_,L"Segoe UI Variable Display",DWRITE_FONT_WEIGHT_BOLD,24);
    auto label=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,16);
    auto hint=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_NORMAL,13);
    auto icon=MakeTextFmt(dwriteFactory_,L"Segoe MDL2 Assets",DWRITE_FONT_WEIGHT_NORMAL,18,DWRITE_TEXT_ALIGNMENT_CENTER);
    auto keyHint=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,13,DWRITE_TEXT_ALIGNMENT_CENTER);
    const float x=w*.5f-399,y=h*.5f-240,list=x+424,right=x+798;
    pickerBounds_=RectF(x-18,y-20,right+18,y+524);
    DrawTextStr(rt,L"Nuevo widget",title.Get(),RectF(list+4,y,right-50,y+44),color(kText));
    auto close=RectF(right-40,y+2,right,y+42);
    DrawTextStr(rt,L"\uE711",icon.Get(),close,color(hoveredKind_==HitKind::PickerClose?kText:kMuted));
    hitRegions_.push_back({close,HitKind::PickerClose,0,0});
    for (int i=0;i<kPickerCount;++i) {
        float top=y+58+i*53.f;
        bool active=i==focusRow_;
        auto rect=RectF(list,top,right,top+48);
        if(active) rt->FillRoundedRectangle(RoundedRect(rect,7,7),color(0xFCFCFE));
        auto fg=active?0x16171Du:0xC1C3CBu;
        DrawTextStr(rt,kPicker[i].icon,icon.Get(),RectF(list+9,top,list+53,top+48),color(fg));
        DrawTextStr(rt,kPicker[i].label,label.Get(),RectF(list+60,top,right-42,top+48),color(fg));
        if(active) DrawTextStr(rt,L"\uE710",icon.Get(),RectF(right-50,top,right-6,top+48),color(fg));
        hitRegions_.push_back({rect,HitKind::PickerRow,0,i});
    }
    const auto cfg=PickerConfig(focusRow_,variant_);
    auto cells=callbacks_.getCellSize ? callbacks_.getCellSize() : SIZE{76,98};
    float rw=float(std::max<LONG>(cells.cx,48)*cfg.gridCols);
    float rh=float(std::max<LONG>(cells.cy,48)*cfg.gridRows);
    float scale=std::min(344.f/rw,256.f/rh);
    float cx=x+172,cy=y+208;
    auto b=RectF(cx-rw*scale/2,cy-rh*scale/2,cx+rw*scale/2,cy+rh*scale/2);
    if(cfg.kind==WidgetKind::Music)
        MusicWidget::DrawMusicCard(rt,dwriteFactory_,b,cfg,media,previewArtBitmap_.Get(),previewBlurredBitmap_.Get(),0,false,false,false,0);
    else if(cfg.kind==WidgetKind::Calendar)
        CalendarWidget::DrawCalendarCard(rt,dwriteFactory_,b,cfg,false,false,false);
    else if(cfg.kind==WidgetKind::Clock)
        ClockWidget::DrawClockCard(rt,dwriteFactory_,b,cfg,time,false,false,false);
    else {
        auto box=RectF(cx-91,cy-91,cx+91,cy+91);
        rt->FillRoundedRectangle(RoundedRect(box,32,32),color(0x383A46,.85f));
        auto glyph=MakeTextFmt(dwriteFactory_,L"Segoe MDL2 Assets",DWRITE_FONT_WEIGHT_NORMAL,78,DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawTextStr(rt,kPicker[focusRow_].icon,glyph.Get(),box,color(kText));
    }
    float top=y+353;
    DrawTextStr(rt,kPicker[focusRow_].label,title.Get(),RectF(x,top,x+290,top+36),color(kText));
    std::wstring detail=std::to_wstring(cfg.gridCols)+L" × "+std::to_wstring(cfg.gridRows);
    if(focusRow_<=1) {
        detail+=L"   ·   ";
        detail+=focusRow_==0 ? ClockStyleName(cfg.style) : MusicStyleName(cfg.musicStyle);
        for(int d:{-1,1}) {
            float ax=x+(d<0?261:305);
            auto rect=RectF(ax,top+10,ax+38,top+48);
            bool hot=hoveredKind_==HitKind::PickerStyle && hoveredValue_==d;
            rt->FillRoundedRectangle(RoundedRect(rect,9,9),color(kText,hot?.25f:.10f));
            DrawTextStr(rt,d<0?L"\uE76B":L"\uE76C",icon.Get(),rect,color(kText));
            hitRegions_.push_back({rect,HitKind::PickerStyle,0,d});
        }
    }
    if(cfg.kind==WidgetKind::Image) detail+=L"   ·   Elegir imagen…";
    if(cfg.kind==WidgetKind::App) detail+=L"   ·   Elegir acceso directo…";
    DrawTextStr(rt,detail,hint.Get(),RectF(x,top+37,x+260,top+63),color(0x88E3BC));
    DrawTextStr(rt,L"↑ ↓  Seleccionar      Enter  Añadir      Esc  Salir",keyHint.Get(),
        RectF(list,y+491,right,y+519),color(kMuted));
}

void WidgetManagerWindow::Show(std::uint32_t selectWidgetId) {
    if (hwnd_ == nullptr) {
        return;
    }
    RefreshWallpapers(true);
    if (selectWidgetId != 0) {
        selectedId_ = selectWidgetId;
        SetPage(Page::EditWidget);
    } else if (page_ == Page::EditWidget && selectedId_ == 0) {
        SetPage(Page::Home);
    }
    Refresh(selectedId_);
    ::ShowWindow(hwnd_, ::IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    ::SetForegroundWindow(hwnd_);
    if (page_ == Page::Home || page_ == Page::ActiveWidgets || page_ == Page::EditWidget) {
        ::SetTimer(hwnd_, kPreviewTimerId, 1000, nullptr);
    } else {
        ::KillTimer(hwnd_, kPreviewTimerId);
    }
}

void WidgetManagerWindow::Hide() const noexcept {
    if (callbacks_.onHide) callbacks_.onHide();
    if (hwnd_ != nullptr) {
        ::KillTimer(hwnd_, kPreviewTimerId);
        ::KillTimer(hwnd_, kSlideTimerId);
        ::KillTimer(hwnd_, kPickerAnimationTimer);
        ::ShowWindow(hwnd_, SW_HIDE);
    }
}

void WidgetManagerWindow::Refresh(std::uint32_t selectWidgetId) {
    if (selectWidgetId != 0) {
        selectedId_ = selectWidgetId;
    }
    if (callbacks_.getWidgets) {
        const auto widgets = callbacks_.getWidgets();
        bool found = false;
        for (const auto& w : widgets) {
            if (w.id == selectedId_) {
                found = true;
                break;
            }
        }
        if (!found) {
            selectedId_ = 0;
            if (page_ == Page::EditWidget) {
                SetPage(Page::ActiveWidgets);
            }
        }
    }
    if (IsVisible()) {
        Render();
    }
}

bool WidgetManagerWindow::EnsureRenderTarget() {
    if (rt_) {
        return true;
    }
    if (hwnd_ == nullptr || d2dFactory_ == nullptr) {
        return false;
    }

    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    const D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
        static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top))
    );

    const HRESULT hr = d2dFactory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            0.0f, 0.0f
        ),
        D2D1::HwndRenderTargetProperties(hwnd_, size),
        rt_.ReleaseAndGetAddressOf()
    );
    if (SUCCEEDED(hr) && rt_) {
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    return SUCCEEDED(hr);
}

void WidgetManagerWindow::ReleaseRenderTarget() noexcept {
    previewArtBitmap_.Reset();
    previewBlurredBitmap_.Reset();
    previewArtVersion_ = 0;
    previewImageCache_.clear();
    previewAppIconCache_.clear();
    pickerLayer_.Reset();
    rt_.Reset();
}

ID2D1Bitmap* WidgetManagerWindow::GetPreviewImageBitmap(ID2D1RenderTarget* rt, const std::wstring& path) {
    if (rt == nullptr || path.empty()) {
        return nullptr;
    }
    const std::uint64_t stamp = ImageWidget::GetFileStamp(path);
    auto it = previewImageCache_.find(path);
    if (it != previewImageCache_.end() && it->second.stamp == stamp) {
        return it->second.bitmap.Get();
    }
    if (previewImageCache_.size() >= (wallpaperPicker_ ? 4u : 24u)) {
        previewImageCache_.clear();
    }
    PreviewImageEntry entry;
    entry.stamp = stamp;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    entry.bitmap = ImageWidget::LoadBitmapFromFile(rt, path);
    if (SUCCEEDED(init)) CoUninitialize();
    const auto [inserted, _] = previewImageCache_.insert_or_assign(path, std::move(entry));
    return inserted->second.bitmap.Get();
}

ID2D1Bitmap* WidgetManagerWindow::GetPreviewAppIconBitmap(ID2D1RenderTarget* rt, const ClockConfig& cfg) {
    if (rt == nullptr) {
        return nullptr;
    }
    const std::wstring key = cfg.appIconImagePath + L"|" + cfg.appIconPath + L"|" +
        cfg.appTargetPath + L"|" + std::to_wstring(cfg.appIconIndex);
    const std::uint64_t stamp = cfg.appIconImagePath.empty()
        ? 0
        : ImageWidget::GetFileStamp(cfg.appIconImagePath);
    auto it = previewAppIconCache_.find(cfg.id);
    if (it != previewAppIconCache_.end() && it->second.key == key && it->second.stamp == stamp) {
        return it->second.bitmap.Get();
    }
    if (previewAppIconCache_.size() >= 32) {
        previewAppIconCache_.clear();
    }
    PreviewAppIconEntry entry;
    entry.key = key;
    entry.stamp = stamp;
    entry.bitmap = AppWidget::LoadIconBitmap(rt, cfg);
    const auto [inserted, _] = previewAppIconCache_.insert_or_assign(cfg.id, std::move(entry));
    return inserted->second.bitmap.Get();
}

void WidgetManagerWindow::LoadWallpaperFolder() {
    wallpaperFolderLoaded_ = true;
    wallpaperFolder_.clear();
    const std::filesystem::path filePath = std::filesystem::path(ConfigStore::GetConfigFilePath()).parent_path() / L"wallpaper_folder.txt";
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return;
    }
    std::string line;
    if (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        const std::wstring wpath = Utf8ToWide(line);
        std::error_code ec;
        if (!wpath.empty() && std::filesystem::is_directory(wpath, ec) && !ec) {
            wallpaperFolder_ = wpath;
        }
    }
}

void WidgetManagerWindow::SaveWallpaperFolder() const {
    const std::filesystem::path dir = std::filesystem::path(ConfigStore::GetConfigFilePath()).parent_path();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path filePath = dir / L"wallpaper_folder.txt";
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }
    if (!wallpaperFolder_.empty()) {
        const std::string utf8 = WideToUtf8(wallpaperFolder_);
        if (!utf8.empty()) {
            out << utf8 << "\n";
        }
    }
}

void WidgetManagerWindow::RefreshWallpapers(bool preserveSelection) {
    if (!wallpaperFolderLoaded_) {
        LoadWallpaperFolder();
    }

    std::wstring previousSelectedPath;
    if (preserveSelection && wallpapersLoaded_ && wallpaperIndex_ >= 0 &&
        wallpaperIndex_ < static_cast<int>(wallpapers_.size())) {
        previousSelectedPath = wallpapers_[wallpaperIndex_].path;
    }

    wchar_t curBuf[MAX_PATH * 2]{};
    currentWallpaperPath_.clear();
    if (::SystemParametersInfoW(SPI_GETDESKWALLPAPER, static_cast<UINT>(std::size(curBuf)), curBuf, 0) && curBuf[0] != L'\0') {
        std::error_code ec;
        if (std::filesystem::is_regular_file(curBuf, ec) && !ec) {
            currentWallpaperPath_ = curBuf;
        }
    }

    std::vector<WallpaperEntry> found;
    if (!wallpaperFolder_.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(wallpaperFolder_, ec) && !ec) {
            std::vector<std::filesystem::path> imageFiles;
            std::filesystem::directory_iterator iter(wallpaperFolder_,
                std::filesystem::directory_options::skip_permission_denied, ec);
            for (; !ec && iter != std::filesystem::directory_iterator{}; iter.increment(ec)) {
                const auto& it = *iter;
                if (!it.is_regular_file(ec) || ec) continue;
                if (IsSupportedWallpaperExt(it.path())) {
                    imageFiles.push_back(it.path());
                }
            }
            std::sort(imageFiles.begin(), imageFiles.end(), [](const auto& a, const auto& b) {
                return _wcsicmp(a.filename().c_str(), b.filename().c_str()) < 0;
            });

            const std::wstring folderName = std::filesystem::path(wallpaperFolder_).filename().wstring();
            const std::wstring subLabel = folderName.empty() ? wallpaperFolder_ : (L"Carpeta: " + folderName);
            found.reserve(imageFiles.size());
            for (const auto& p : imageFiles) {
                WallpaperEntry entry{};
                entry.path = p.wstring();
                entry.title = BuildWallpaperTitle(p, false, true);
                entry.subtitle = subLabel;
                entry.isCustom = true;
                found.push_back(std::move(entry));
            }
        }
    }

    wallpapers_ = std::move(found);
    wallpapersLoaded_ = true;

    if (wallpapers_.empty()) {
        wallpaperIndex_ = 0;
        prevWallpaperIndex_ = 0;
        wallpaperSlideOffset_ = 0.0f;
        return;
    }

    int targetIdx = 0;
    if (previousSelectedPath.empty()) previousSelectedPath = currentWallpaperPath_;
    if (!previousSelectedPath.empty()) {
        const std::wstring targetLower = ToLowerCopy(previousSelectedPath);
        for (int i = 0; i < static_cast<int>(wallpapers_.size()); ++i) {
            if (ToLowerCopy(wallpapers_[i].path) == targetLower) {
                targetIdx = i;
                break;
            }
        }
    }
    wallpaperIndex_ = targetIdx;
    prevWallpaperIndex_ = targetIdx;
}

void WidgetManagerWindow::NavigateWallpaper(int delta) {
    if (wallpapers_.size() <= 1 || delta == 0) {
        return;
    }
    const int count = static_cast<int>(wallpapers_.size());
    prevWallpaperIndex_ = wallpaperIndex_;
    wallpaperIndex_ = (wallpaperIndex_ + delta % count + count) % count;
    wallpaperSlideOffset_ = (delta > 0) ? 1.0f : -1.0f;
    if (hwnd_ != nullptr && IsVisible()) {
        ::SetTimer(hwnd_, kSlideTimerId, 16, nullptr);
    }
    Render();
}

void WidgetManagerWindow::SelectWallpaperIndex(int index) {
    if (wallpapers_.empty()) {
        return;
    }
    const int count = static_cast<int>(wallpapers_.size());
    const int clamped = std::clamp(index, 0, count - 1);
    if (clamped == wallpaperIndex_) {
        return;
    }
    const int delta = (clamped > wallpaperIndex_) ? 1 : -1;
    prevWallpaperIndex_ = wallpaperIndex_;
    wallpaperIndex_ = clamped;
    wallpaperSlideOffset_ = (delta > 0) ? 1.0f : -1.0f;
    if (hwnd_ != nullptr && IsVisible()) {
        ::SetTimer(hwnd_, kSlideTimerId, 16, nullptr);
    }
    Render();
}

bool WidgetManagerWindow::ApplySelectedWallpaper() {
    if (wallpapers_.empty() || wallpaperIndex_ < 0 ||
        wallpaperIndex_ >= static_cast<int>(wallpapers_.size())) {
        return false;
    }
    const std::wstring& path = wallpapers_[wallpaperIndex_].path;
    if (!::SystemParametersInfoW(
            SPI_SETDESKWALLPAPER,
            0,
            const_cast<wchar_t*>(path.c_str()),
            SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) {
        ::MessageBoxW(hwnd_, L"Windows no pudo aplicar esta imagen como fondo de pantalla.", L"VoidShell — Fondo", MB_ICONWARNING | MB_OK);
        return false;
    }
    currentWallpaperPath_ = path;
    Render();
    return true;
}

void WidgetManagerWindow::PickWallpaperFolder() {
    const HRESULT initHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool mustUninit = (initHr == S_OK || initHr == S_FALSE);

    std::wstring pickedFolder;
    {
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if (SUCCEEDED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf())))) {
            DWORD opts = 0;
            dialog->GetOptions(&opts);
            dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
            dialog->SetTitle(L"Seleccionar carpeta de wallpapers");

            if (!wallpaperFolder_.empty()) {
                Microsoft::WRL::ComPtr<IShellItem> initialFolder;
                if (SUCCEEDED(::SHCreateItemFromParsingName(wallpaperFolder_.c_str(), nullptr, IID_PPV_ARGS(initialFolder.GetAddressOf())))) {
                    dialog->SetFolder(initialFolder.Get());
                }
            }

            if (SUCCEEDED(dialog->Show(hwnd_))) {
                Microsoft::WRL::ComPtr<IShellItem> result;
                if (SUCCEEDED(dialog->GetResult(result.GetAddressOf()))) {
                    PWSTR pszPath = nullptr;
                    if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath != nullptr) {
                        pickedFolder.assign(pszPath);
                        ::CoTaskMemFree(pszPath);
                    }
                }
            }
        }
    }

    if (mustUninit) {
        ::CoUninitialize();
    }

    if (!pickedFolder.empty()) {
        wallpaperFolder_ = std::move(pickedFolder);
        SaveWallpaperFolder();
        wallpaperSlideOffset_ = 0.0f;
        RefreshWallpapers(false);
        Render();
    }
}

void WidgetManagerWindow::SyncPreviewArtBitmap(ID2D1RenderTarget* rt, const MediaSnapshot& meta) {
    if (!callbacks_.mediaMonitor || meta.artVersion == previewArtVersion_) {
        return;
    }
    previewArtVersion_ = meta.artVersion;
    previewArtBitmap_.Reset();
    previewBlurredBitmap_.Reset();

    const MediaSnapshot full = callbacks_.mediaMonitor->GetSnapshot();
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );

    if (full.artWidth > 0 && full.artHeight > 0 && !full.artBgra.empty()) {
        rt->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(full.artWidth), static_cast<UINT32>(full.artHeight)),
            full.artBgra.data(),
            static_cast<UINT32>(full.artWidth * 4),
            props,
            previewArtBitmap_.ReleaseAndGetAddressOf()
        );
    }

    if (full.blurredWidth > 0 && full.blurredHeight > 0 && !full.blurredBgra.empty()) {
        rt->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(full.blurredWidth), static_cast<UINT32>(full.blurredHeight)),
            full.blurredBgra.data(),
            static_cast<UINT32>(full.blurredWidth * 4),
            props,
            previewBlurredBitmap_.ReleaseAndGetAddressOf()
        );
    }
}

bool WidgetManagerWindow::PtInRectF(const D2D1_RECT_F& r, D2D1_POINT_2F pt) noexcept {
    return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
}

D2D1_POINT_2F WidgetManagerWindow::PixelsToDips(int px, int py) const noexcept {
    if (rt_) {
        float dpiX = 96.0f;
        float dpiY = 96.0f;
        rt_->GetDpi(&dpiX, &dpiY);
        return D2D1::Point2F(px * 96.0f / dpiX, py * 96.0f / dpiY);
    }
    return D2D1::Point2F(static_cast<float>(px), static_cast<float>(py));
}

const WidgetManagerWindow::HitRegion* WidgetManagerWindow::HitTest(D2D1_POINT_2F pt) const noexcept {
    for (auto it = hitRegions_.rbegin(); it != hitRegions_.rend(); ++it) {
        if (pt.y < kTopNavHeight && it->rect.bottom > kTopNavHeight) continue;
        if (PtInRectF(it->rect, pt)) {
            return &(*it);
        }
    }
    return nullptr;
}

void WidgetManagerWindow::UpdateHover(D2D1_POINT_2F pt) {
    const HitRegion* hit = HitTest(pt);
    const HitKind kind = hit ? hit->kind : HitKind::None;
    const std::uint32_t id = hit ? hit->id : 0;
    const int value = hit ? hit->value : 0;

    if (kind != hoveredKind_ || id != hoveredId_ || value != hoveredValue_) {
        hoveredKind_ = kind;
        hoveredId_ = id;
        hoveredValue_ = value;

        ::SetCursor(::LoadCursorW(nullptr, kind != HitKind::None ? IDC_HAND : IDC_ARROW));
        Render();
    }
}

void WidgetManagerWindow::ApplyOpacityAt(float dipX) {
    if (!callbacks_.getWidgets || !callbacks_.onUpdateWidget) {
        return;
    }
    const float w = opacityTrackRect_.right - opacityTrackRect_.left;
    if (w <= 1.0f) {
        return;
    }
    const float t = std::clamp((dipX - opacityTrackRect_.left) / w, 0.0f, 1.0f);
    const float opacity = 0.25f + t * (0.96f - 0.25f);

    const auto widgets = callbacks_.getWidgets();
    for (auto cfg : widgets) {
        if (cfg.id == selectedId_) {
            cfg.opacity = opacity;
            callbacks_.onUpdateWidget(cfg, false);
            break;
        }
    }
    Render();
}

void WidgetManagerWindow::ApplyDiscreteSliderAt(HitKind kind, float dipX) {
    D2D1_RECT_F track{};
    int steps = 0;
    switch (kind) {
    case HitKind::SizeSlider:
        track = sizeTrackRect_;
        steps = sizeTrackSteps_;
        break;
    case HitKind::SizeColsSlider:
        track = colsTrackRect_;
        steps = colsTrackSteps_;
        break;
    case HitKind::SizeRowsSlider:
        track = rowsTrackRect_;
        steps = rowsTrackSteps_;
        break;
    default:
        return;
    }
    if (steps <= 1 || track.right <= track.left || !callbacks_.getWidgets || !callbacks_.onUpdateWidget) {
        return;
    }

    const float t = std::clamp((dipX - track.left) / (track.right - track.left), 0.0f, 1.0f);
    const int step = static_cast<int>(std::lround(t * static_cast<float>(steps - 1)));

    for (auto cfg : callbacks_.getWidgets()) {
        if (cfg.id != selectedId_) {
            continue;
        }
        if (kind == HitKind::SizeSlider) {
            if (cfg.kind != WidgetKind::Image) {
                const auto presets = SizeOptions(cfg);
                if (step < 0 || step >= static_cast<int>(presets.size())) return;
                if (cfg.gridCols == presets[step].cols && cfg.gridRows == presets[step].rows) {
                    return;
                }
                cfg.gridCols = presets[step].cols;
                cfg.gridRows = presets[step].rows;
            }
        } else if (kind == HitKind::SizeColsSlider) {
            const int cols = std::clamp(kImageMinCells + step, kImageMinCells, kImageMaxCols);
            if (cfg.gridCols == cols) {
                return;
            }
            cfg.gridCols = cols;
        } else if (kind == HitKind::SizeRowsSlider) {
            const int rows = std::clamp(kImageMinCells + step, kImageMinCells, kImageMaxCells);
            if (cfg.gridRows == rows) {
                return;
            }
            cfg.gridRows = rows;
        }
        callbacks_.onUpdateWidget(cfg, true);
        Render();
        break;
    }
}

void WidgetManagerWindow::DrawDiscreteSlider(
    ID2D1RenderTarget* rt,
    const D2D1_RECT_F& area,
    int minValue,
    int maxValue,
    int value,
    const wchar_t* title,
    const std::wstring& valueLabel,
    const std::wstring& /*bubbleLabel*/,
    ID2D1Brush* accentBrush,
    ID2D1Brush* textMain,
    ID2D1Brush* textSub,
    IDWriteTextFormat* sectionFmt,
    IDWriteTextFormat* valueFmt,
    HitKind hitKind,
    std::uint32_t widgetId
) {
    const int steps = std::max(1, maxValue - minValue + 1);
    const int current = std::clamp(value, minValue, maxValue);
    const float frac = (steps > 1) ? static_cast<float>(current - minValue) / static_cast<float>(steps - 1) : 0.0f;
    const bool isHov = (hoveredKind_ == hitKind);

    DrawTextStr(rt, title, sectionFmt, D2D1::RectF(area.left, area.top, area.right, area.top + 18.0f), textSub);
    DrawTextStr(rt, valueLabel, valueFmt, D2D1::RectF(area.left, area.top, area.right, area.top + 18.0f), isHov ? textMain : textSub);

    const float x0=area.left+8, x1=area.right-8, cy=area.top+39;
    const float thumbX=x0+(x1-x0)*frac;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> track;
    rt->CreateSolidColorBrush(D2D1::ColorF(0x626262u),&track);
    rt->DrawLine({x0,cy},{x1,cy},track.Get(),4);
    rt->DrawLine({x0,cy},{thumbX,cy},accentBrush,4);
    for(int i=0;i<steps;++i){
        float tx=x0+(x1-x0)*i/std::max(1,steps-1);
        rt->FillEllipse(D2D1::Ellipse({tx,cy},3,3),i<=current?accentBrush:textSub);
    }
    float radius=isHov?10.f:8.f;
    rt->FillEllipse(D2D1::Ellipse({thumbX,cy},radius,radius),textMain);
    const auto hitRect=D2D1::RectF(area.left,area.top+19,area.right,area.top+60);
    hitRegions_.push_back({ hitRect, hitKind, widgetId, current });

    switch (hitKind) {
    case HitKind::SizeSlider:
        sizeTrackRect_ = D2D1::RectF(x0, hitRect.top, x1, hitRect.bottom);
        sizeTrackSteps_ = steps;
        break;
    case HitKind::SizeColsSlider:
        colsTrackRect_ = D2D1::RectF(x0, hitRect.top, x1, hitRect.bottom);
        colsTrackSteps_ = steps;
        break;
    case HitKind::SizeRowsSlider:
        rowsTrackRect_ = D2D1::RectF(x0, hitRect.top, x1, hitRect.bottom);
        rowsTrackSteps_ = steps;
        break;
    default:
        break;
    }
}

void WidgetManagerWindow::HandleClick(D2D1_POINT_2F pt) {
    const HitRegion* hit = HitTest(pt);
    if (hit == nullptr) {
        return;
    }

    auto findSelected = [&]() -> std::pair<bool, ClockConfig> {
        if (!callbacks_.getWidgets) {
            return { false, {} };
        }
        for (const auto& w : callbacks_.getWidgets()) {
            if (w.id == selectedId_) {
                return { true, w };
            }
        }
        return { false, {} };
    };

    switch (hit->kind) {
    case HitKind::NavHome:
    case HitKind::GoHome:
        SetPage(Page::Home);
        Render();
        break;
    case HitKind::NavActiveWidgets:
    case HitKind::GoActiveWidgets:
    case HitKind::BackToActive:
        if (quick_) { Hide(); break; }
        SetPage(Page::ActiveWidgets);
        Render();
        break;
    case HitKind::NavDesktops:
        SetPage(Page::Desktops);
        Render();
        break;
    case HitKind::NavSettings:
        SetPage(Page::Settings);
        Render();
        break;
    case HitKind::WallpaperPrev:
        NavigateWallpaper(-1);
        break;
    case HitKind::WallpaperNext:
        NavigateWallpaper(1);
        break;
    case HitKind::WallpaperSelectIndex:
        SelectWallpaperIndex(hit->value);
        break;
    case HitKind::WallpaperApply:
        ApplySelectedWallpaper();
        break;
    case HitKind::WallpaperPickFolder:
        PickWallpaperFolder();
        break;

    case HitKind::AddVolumeWidget:
    case HitKind::AddWithStyle:
        if (callbacks_.onAddWidget) {
            const std::uint32_t newId = callbacks_.onAddWidget(WidgetKind::Clock, hit->kind == HitKind::AddVolumeWidget ? ClockStyle::Volume : static_cast<ClockStyle>(hit->value), MusicStyle::ClassicDark);
            if (newId != 0) {
                selectedId_ = newId;
                SetPage(Page::EditWidget);
            }
            Render();
        }
        break;
    case HitKind::AddMusicWidget:
        if (callbacks_.onAddWidget) {
            const std::uint32_t newId = callbacks_.onAddWidget(WidgetKind::Music, ClockStyle::Minimal, static_cast<MusicStyle>(hit->value));
            if (newId != 0) {
                selectedId_ = newId;
                SetPage(Page::EditWidget);
            }
            Render();
        }
        break;
    case HitKind::AddCalendarWidget:
        if (callbacks_.onAddWidget) {
            const std::uint32_t newId = callbacks_.onAddWidget(WidgetKind::Calendar, ClockStyle::Minimal, MusicStyle::ClassicDark);
            if (newId != 0) {
                selectedId_ = newId;
                SetPage(Page::EditWidget);
            }
            Render();
        }
        break;
    case HitKind::AddImageWidget:
        if (callbacks_.onAddImageWidget) {
            std::wstring path;
            if (ImageWidget::PickImagePath(hwnd_, path)) {
                const std::uint32_t newId = callbacks_.onAddImageWidget(path);
                if (newId != 0) {
                    selectedId_ = newId;
                    SetPage(Page::EditWidget);
                }
            }
            Render();
        }
        break;
    case HitKind::AddAppWidget:
        if (callbacks_.onAddAppWidget) {
            const std::uint32_t newId = callbacks_.onAddAppWidget(L"");
            if (newId != 0) {
                selectedId_ = newId;
                SetPage(Page::EditWidget);
            }
            Render();
        }
        break;
    case HitKind::PickAppShortcut: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget) {
            std::wstring path;
            if (AppWidget::PickShortcutPath(hwnd_, path)) {
                std::wstring error;
                if (AppWidget::ResolveShortcut(path, cfg, &error)) {
                    callbacks_.onUpdateWidget(cfg, false);
                } else {
                    ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — acceso directo", MB_ICONWARNING | MB_OK);
                }
            }
            Render();
        }
        break;
    }
    case HitKind::PickAppIcon: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget) {
            if (AppWidget::PickIconPath(hwnd_, cfg.appIconImagePath)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::PickAppBackground: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget &&
            AppWidget::PickBackgroundColor(hwnd_, cfg.appBackgroundRgb)) {
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::AppIconFitOption: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget &&
            hit->value >= static_cast<int>(ImageFit::Cover) && hit->value <= static_cast<int>(ImageFit::Stretch)) {
            cfg.appIconFit = static_cast<ImageFit>(hit->value);
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleAppIconInset: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget) {
            cfg.appIconInset = !cfg.appIconInset;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ClearAppIcon: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::App && callbacks_.onUpdateWidget && !cfg.appIconImagePath.empty()) {
            cfg.appIconImagePath.clear();
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::PickImage: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Image && callbacks_.onUpdateWidget) {
            if (ImageWidget::PickImagePath(hwnd_, cfg.imagePath)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::PickClockBackground:
    case HitKind::PickClockBorder: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Clock && callbacks_.onUpdateWidget) {
            std::uint32_t& color = hit->kind == HitKind::PickClockBackground
                ? cfg.clockBackgroundRgb
                : cfg.clockBorderRgb;
            if (ShowColorPickerDialog(hwnd_, color)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::PickClockFont: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Clock && callbacks_.onUpdateWidget) {
            LOGFONTW font{};
            const int fontSizeDip = cfg.clockFontSize > 0 ? cfg.clockFontSize : 64;
            HDC screenDc = ::GetDC(hwnd_);
            const int dpiY = std::max(1, screenDc ? ::GetDeviceCaps(screenDc, LOGPIXELSY) : 96);
            if (screenDc) {
                ::ReleaseDC(hwnd_, screenDc);
            }
            font.lfHeight = -::MulDiv(fontSizeDip, dpiY, 96);
            if (!cfg.customFontFamily.empty()) {
                const std::size_t length = std::min(cfg.customFontFamily.size(), static_cast<std::size_t>(LF_FACESIZE - 1));
                std::copy_n(cfg.customFontFamily.c_str(), length, font.lfFaceName);
            }
            CHOOSEFONTW dialog{};
            dialog.lStructSize = sizeof(dialog);
            dialog.hwndOwner = hwnd_;
            dialog.lpLogFont = &font;
            dialog.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_LIMITSIZE;
            dialog.iPointSize = ::MulDiv(fontSizeDip, 720, dpiY);
            dialog.nSizeMin = 9;
            dialog.nSizeMax = 120;
            dialog.nFontType = SCREEN_FONTTYPE;
            if (::ChooseFontW(&dialog) && font.lfFaceName[0] != L'\0') {
                cfg.customFontFamily = font.lfFaceName;
                cfg.clockFontSize = std::clamp(::MulDiv(dialog.iPointSize, dpiY, 720), 12, 200);
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::ClearImage: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Image && callbacks_.onUpdateWidget) {
            cfg.imagePath.clear();
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ImageFitOption: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Image && callbacks_.onUpdateWidget) {
            cfg.imageFit = static_cast<ImageFit>(std::clamp(hit->value, 0, 2));
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::OpenEditWidget:
        selectedId_ = hit->id;
        SetPage(Page::EditWidget);
        Render();
        break;
    case HitKind::DeleteWidget:
        if (callbacks_.onRemoveWidget) {
            callbacks_.onRemoveWidget(hit->id);
        }
        break;
    case HitKind::RemoveSelected:
        if (callbacks_.onRemoveWidget) {
            const std::uint32_t targetId = hit->id;
            if (quick_) Hide();
            else SetPage(Page::ActiveWidgets);
            callbacks_.onRemoveWidget(targetId);
        }
        break;
    case HitKind::StyleOption: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.style = static_cast<ClockStyle>(hit->value);
            if (cfg.style >= ClockStyle::Dial) {
                cfg.gridCols = cfg.style == ClockStyle::Dial ? 2 : (cfg.style == ClockStyle::Batteries ? 3 : 4);
                cfg.gridRows = 2;
            }
            if (cfg.style == ClockStyle::SplitXL) {
                cfg.showSeconds = false;
            }
            callbacks_.onUpdateWidget(cfg, cfg.style >= ClockStyle::Dial);
            Render();
        }
        break;
    }
    case HitKind::MusicStyleOption: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.musicStyle = static_cast<MusicStyle>(hit->value);
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::AccentSwatch: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget && hit->value >= 0 && hit->value < kAccentPaletteCount) {
            cfg.accentRgb = kAccentPalette[hit->value].rgb;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::PickAccentColor: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Clock && callbacks_.onUpdateWidget) {
            if (ShowColorPickerDialog(hwnd_, cfg.accentRgb)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::PickCalendarBackground: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Calendar && callbacks_.onUpdateWidget) {
            if (ShowColorPickerDialog(hwnd_, cfg.backgroundRgb)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::PickCalendarFont: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Calendar && callbacks_.onUpdateWidget) {
            if (ShowColorPickerDialog(hwnd_, cfg.calendarFontRgb)) {
                callbacks_.onUpdateWidget(cfg, false);
            }
            Render();
        }
        break;
    }
    case HitKind::OpacitySlider:
        ApplyOpacityAt(pt.x);
        break;
    case HitKind::SizeSlider:
    case HitKind::SizeColsSlider:
    case HitKind::SizeRowsSlider:
        ApplyDiscreteSliderAt(hit->kind, pt.x);
        break;
    case HitKind::ChooseIndicators: {
        auto [ok, cfg] = findSelected();
        if (!ok || !callbacks_.onUpdateWidget) break;
        HMENU menu = CreatePopupMenu();
        constexpr int count = static_cast<int>(Indicator::Count);
        auto& slots = cfg.indicators;
        const bool last = std::count(slots.begin(),slots.end(),Indicator::Empty) == 3;
        for (int i=0; i<4; ++i) {
            HMENU choices = CreatePopupMenu();
            int current = static_cast<int>(slots[i]);
            for (int j=0; j<count; ++j) {
                UINT flags = MF_STRING;
                if (j == current) flags |= MF_CHECKED;
                if (!j && last && current) flags |= MF_GRAYED;
                AppendMenuW(choices,flags,1+i*count+j,kIndicatorNames[j]);
            }
            auto name = std::to_wstring(i+1) + L" · " + (current ? kIndicatorNames[current] : L"Oculto");
            AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(choices),name.c_str());
        }
        POINT cursor{};
        GetCursorPos(&cursor);
        int choice = TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,cursor.x,cursor.y,0,hwnd_,nullptr);
        DestroyMenu(menu);
        if (!choice) break;
        int index = (choice-1)/count;
        auto next = static_cast<Indicator>((choice-1)%count);
        auto other = std::find(slots.begin(),slots.end(),next);
        if (next != Indicator::Empty && other != slots.end()) *other = slots[index];
        slots[index] = next;
        callbacks_.onUpdateWidget(cfg,false);
        Render();
        break;
    }
    case HitKind::ChooseCity: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget && EditCity(hwnd_,cfg.city)) {
            callbacks_.onUpdateWidget(cfg,false);
            Render();
        }
        break;
    }
    case HitKind::Toggle24Hour: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.use24Hour = !cfg.use24Hour;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleSeconds: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.showSeconds = !cfg.showSeconds;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::CycleClockBorderWidth: {
        auto [ok, cfg] = findSelected();
        if (ok && cfg.kind == WidgetKind::Clock && callbacks_.onUpdateWidget) {
            cfg.clockBorderWidth = cfg.clockBorderWidth >= 10 ? 1 : cfg.clockBorderWidth + 1;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleDate: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.showDate = !cfg.showDate;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleShowBorder: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.showBorder = !cfg.showBorder;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleShowBackground: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.showBackground = !cfg.showBackground;
            if (!cfg.showBackground) cfg.blurArtBackground = false;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleBlurBg: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.blurArtBackground = !cfg.blurArtBackground;
            if ((cfg.kind == WidgetKind::Clock || cfg.kind == WidgetKind::Music) && cfg.blurArtBackground) cfg.showBackground = true;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::SnapPreset:
        if (callbacks_.onSnapWidget) {
            callbacks_.onSnapWidget(selectedId_, static_cast<ClockSnapPreset>(hit->value));
        }
        Render();
        break;
    case HitKind::ResolveCollisions:
        if (callbacks_.onResolveCollisions) {
            callbacks_.onResolveCollisions();
        }
        Render();
        break;
    case HitKind::RemoveAllWidgets:
        if (callbacks_.onRemoveAllWidgets) {
            callbacks_.onRemoveAllWidgets();
        }
        Render();
        break;
    case HitKind::SaveDesktop: {
        std::wstring name;
        if (PromptDesktopName(hwnd_, name) && callbacks_.onSaveDesktop) {
            std::wstring error;
            if (!callbacks_.onSaveDesktop(name, error)) {
                ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — guardar diseño", MB_ICONWARNING | MB_OK);
            }
            Render();
        }
        break;
    }
    case HitKind::ImportDesktop: {
        std::wstring path;
        if (PickDesktopArchiveToImport(hwnd_, path) && callbacks_.onImportDesktop) {
            std::wstring error;
            if (!callbacks_.onImportDesktop(path, error)) {
                ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — importar diseño", MB_ICONWARNING | MB_OK);
            }
            Render();
        }
        break;
    }
    case HitKind::ApplyDesktop: {
        const std::wstring name = hit->text;
        if (callbacks_.onApplyDesktop) {
            std::wstring error;
            if (!callbacks_.onApplyDesktop(name, error)) {
                ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — aplicar diseño", MB_ICONWARNING | MB_OK);
            }
            Render();
        }
        break;
    }
    case HitKind::ExportDesktop: {
        const std::wstring name = hit->text;
        std::wstring path;
        if (PickDesktopArchiveToExport(hwnd_, name, path) && callbacks_.onExportDesktop) {
            std::wstring error;
            if (!callbacks_.onExportDesktop(name, path, error)) {
                ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — exportar diseño", MB_ICONWARNING | MB_OK);
            }
        }
        break;
    }
    case HitKind::DeleteDesktop: {
        const std::wstring name = hit->text;
        const std::wstring question = L"¿Borrar el diseño \"" + name + L"\" y sus imágenes guardadas?";
        if (::MessageBoxW(hwnd_, question.c_str(), L"VoidShell — borrar diseño", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES &&
            callbacks_.onDeleteDesktop) {
            std::wstring error;
            if (!callbacks_.onDeleteDesktop(name, error)) {
                ::MessageBoxW(hwnd_, error.c_str(), L"VoidShell — borrar diseño", MB_ICONWARNING | MB_OK);
            }
            Render();
        }
        break;
    }
    case HitKind::CellSpacing:
        if (callbacks_.onSetFixedSpacing) callbacks_.onSetFixedSpacing(hit->value == 1);
        Render();
        break;
    case HitKind::ToggleShellNew:
        if (!shellnew::configure(!shellnew::enabled()))
            MessageBoxW(hwnd_,L"No se pudo cambiar la integración con Windows.",L"VoidShell",MB_ICONWARNING);
        Render();
        break;
    case HitKind::OpenConfigFolder:
        if (callbacks_.onOpenConfigFolder) {
            callbacks_.onOpenConfigFolder();
        }
        break;
    case HitKind::ExitApp:
        if (callbacks_.onExitApp) {
            callbacks_.onExitApp();
        }
        break;
    default:
        break;
    }
}

void WidgetManagerWindow::DrawHomeIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush) {
    // Simple crisp house outline
    const float r = 7.0f;
    rt->DrawLine(D2D1::Point2F(cx - r, cy), D2D1::Point2F(cx, cy - r), brush, 1.5f);
    rt->DrawLine(D2D1::Point2F(cx, cy - r), D2D1::Point2F(cx + r, cy), brush, 1.5f);
    rt->DrawLine(D2D1::Point2F(cx - r + 2.0f, cy - 1.0f), D2D1::Point2F(cx - r + 2.0f, cy + r), brush, 1.4f);
    rt->DrawLine(D2D1::Point2F(cx + r - 2.0f, cy - 1.0f), D2D1::Point2F(cx + r - 2.0f, cy + r), brush, 1.4f);
    rt->DrawLine(D2D1::Point2F(cx - r + 2.0f, cy + r), D2D1::Point2F(cx + r - 2.0f, cy + r), brush, 1.4f);
}

void WidgetManagerWindow::DrawGridIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush) {
    // 2x2 rounded grid outline
    const float s = 5.4f;
    const float g = 1.6f;
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - g - s, cy - g - s, cx - g, cy - g), 1.5f, 1.5f), brush, 1.3f);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + g, cy - g - s, cx + g + s, cy - g), 1.5f, 1.5f), brush, 1.3f);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - g - s, cy + g, cx - g, cy + g + s), 1.5f, 1.5f), brush, 1.3f);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + g, cy + g, cx + g + s, cy + g + s), 1.5f, 1.5f), brush, 1.3f);
}

void WidgetManagerWindow::DrawSettingsIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush) {
    // Clean gear ring with 6 short teeth
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.6f, 4.6f), brush, 1.4f);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 1.8f, 1.8f), brush, 1.2f);
    for (int i = 0; i < 6; ++i) {
        const float ang = static_cast<float>(i) * (kPi / 3.0f);
        rt->DrawLine(
            D2D1::Point2F(cx + 5.0f * std::cos(ang), cy + 5.0f * std::sin(ang)),
            D2D1::Point2F(cx + 7.4f * std::cos(ang), cy + 7.4f * std::sin(ang)),
            brush,
            1.6f
        );
    }
}

void WidgetManagerWindow::Render() {
    if (!EnsureRenderTarget()) {
        return;
    }
    if (!quick_ && !wallpapersLoaded_) {
        RefreshWallpapers(true);
    }

    hitRegions_.clear();

    // Use the same logical coordinates for painting and pointer events.
    auto pixels = rt_->GetPixelSize();
    float dpi = GetDpiForWindow(hwnd_)/96.f;
    float fit = std::min(pixels.width/1040.f,pixels.height/742.f);
    float scale = std::min(fit,std::clamp(fit*.89f,dpi,dpi*1.35f));
    if (scale<=0) return;
    rt_->SetDpi(96.f*scale,96.f*scale);
    const auto size = rt_->GetSize();
    const float w = size.width, h = size.height;

    if (quick_) {
        const bool editing=page_==Page::EditWidget;
        ClockConfig cfg{};
        if (editing) {
            const auto widgets=callbacks_.getWidgets();
            const auto it=std::find_if(widgets.begin(),widgets.end(),[this](const auto& c){return c.id==selectedId_;});
            if (it==widgets.end()) { Hide(); return; }
            cfg=*it;
        }
        const auto media=callbacks_.mediaMonitor ? callbacks_.mediaMonitor->GetMetadataSnapshot() : MediaSnapshot{};
        SyncPreviewArtBitmap(rt_.Get(),media);
        rt_->BeginDraw();
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        constexpr float durationMs = 240.f;
        const float t = pickerStarted_ ? std::min(1.f, float(GetTickCount64()-pickerStarted_)/durationMs) : 1.f;
        const float remaining = 1.f-t;
        const float ease = 1.f-remaining*remaining*remaining;
        if (pickerStarted_ && t>=1.f) {
            KillTimer(hwnd_,kPickerAnimationTimer);
            pickerStarted_=0;
        }
        rt_->Clear(D2D1::ColorF(0x06080Du,.16f+.36f*ease));
        if (t<1.f && !pickerLayer_) rt_->CreateLayer(pickerLayer_.GetAddressOf());
        const bool fade = t<1.f && pickerLayer_;
        if (fade) {
            auto params=D2D1::LayerParameters(editing ? D2D1::RectF(0,0,w,h) :
                D2D1::RectF(w*.5f-440,h*.5f-280,w*.5f+440,h*.5f+320));
            params.opacity=ease;
            rt_->PushLayer(params,pickerLayer_.Get());
        }
        // Offset layout and hit regions together, including during rapid clicks.
        if (wallpaperPicker_) {
            DrawWallpaperPicker(w, h, 18.f*(1.f-ease));
        } else if (editing) {
            constexpr float editorW=1000, editorH=710;
            float x=(w-editorW)/2, y=(h-editorH)/2+18.f*(1.f-ease);
            pickerBounds_=D2D1::RectF(x,y+60,x+editorW,y+editorH);
            DrawEditWidgetPage(rt_.Get(),x,editorW,y+editorH,cfg,ClockWidget::CaptureLocalTime(cfg.use24Hour),media);
        } else {
            DrawPicker(w,h+36.f*(1.f-ease),ClockWidget::CaptureLocalTime(true),media);
        }
        if (fade) rt_->PopLayer();
        if (rt_->EndDraw()==D2DERR_RECREATE_TARGET) ReleaseRenderTarget();
        return;
    }

    const auto widgets = callbacks_.getWidgets ? callbacks_.getWidgets() : std::vector<ClockConfig>{};
    const ClockConfig* selected = nullptr;
    for (const auto& item : widgets) {
        if (item.id == selectedId_) {
            selected = &item;
            break;
        }
    }
    if (page_ == Page::EditWidget && selected == nullptr) {
        SetPage(Page::ActiveWidgets);
    }

    const bool livePreview = page_ == Page::Home || page_ == Page::ActiveWidgets || page_ == Page::EditWidget;
    const ClockTimeSnapshot time = page_ == Page::Settings
        ? ClockTimeSnapshot{}
        : ClockWidget::CaptureLocalTime(selected ? selected->use24Hour : true);
    const MediaSnapshot media = livePreview && callbacks_.mediaMonitor
        ? callbacks_.mediaMonitor->GetMetadataSnapshot()
        : MediaSnapshot{};
    if (livePreview) {
        SyncPreviewArtBitmap(rt_.Get(), media);
    }

    rt_->BeginDraw();
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->Clear(D2D1::ColorF(0x191A20u, 0.57f));

    // Main page content clipped below top navigation bar
    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, kTopNavHeight, w, h), D2D1_ANTIALIAS_MODE_ALIASED);
    switch (page_) {
    case Page::Home:
        DrawHomePage(rt_.Get(), 0.0f, w, h, time, media);
        break;
    case Page::ActiveWidgets:
        DrawActiveWidgetsPage(rt_.Get(), 0.0f, w, h, widgets, time, media);
        break;
    case Page::Desktops:
        DrawDesktopsPage(rt_.Get(), 0.0f, w, h);
        break;
    case Page::EditWidget:
        if (selected != nullptr) {
            DrawEditWidgetPage(rt_.Get(), 0.0f, w, h, *selected, time, media);
        }
        break;
    case Page::Settings:
        DrawSettingsPage(rt_.Get(), 0.0f, w, h, widgets.size());
        break;
    }
    rt_->PopAxisAlignedClip();

    if (maxScrollY_>0) {
        float length=h-kTopNavHeight-20;
        float thumb=length*length/(length+maxScrollY_);
        float y=kTopNavHeight+10+(length-thumb)*scrollY_/maxScrollY_;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bar;
        rt_->CreateSolidColorBrush(D2D1::ColorF(kMuted,.42f),&bar);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(w-9,y,w-5,y+thumb),2,2),bar.Get());
    }
    // Top navigation bar drawn on top so hits/labels stay crisp
    DrawTopNavBar(rt_.Get(), w, widgets.size());

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseRenderTarget();
    }
}

void WidgetManagerWindow::DrawTopNavBar(ID2D1HwndRenderTarget* rt, float w, std::size_t activeCount) {
    using namespace D2D1;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    rt->CreateSolidColorBrush(ColorF(kLine),&brush);
    auto color=[&](UINT32 rgb){ brush->SetColor(ColorF(rgb)); return brush.Get(); };
    rt->DrawLine(Point2F(0,71),Point2F(w,71),brush.Get());
    auto title=MakeTextFmt(dwriteFactory_,L"Segoe UI Variable Display",DWRITE_FONT_WEIGHT_BOLD,21);
    auto label=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,14,DWRITE_TEXT_ALIGNMENT_CENTER);
    for (int i=0;i<4;i++) {
        float x=30+(i%2)*14.f,y=23+(i/2)*14.f;
        rt->FillRoundedRectangle(RoundedRect(RectF(x,y,x+11,y+11),3,3),color(i==1?kText:kAccent));
    }
    DrawTextStr(rt,L"VoidShell",title.Get(),RectF(67,0,205,70),color(kText));
    auto tab=[&](float x,float width,std::wstring name,HitKind kind,bool active) {
        auto r=RectF(x,16,x+width,55);
        if (active || hoveredKind_==kind)
            rt->FillRoundedRectangle(RoundedRect(r,12,12),color(active?0x393C55:kHover));
        DrawTextStr(rt,name,label.Get(),r,color(active?kAccent:hoveredKind_==kind?kText:kMuted));
        hitRegions_.push_back({r,kind,0,0});
    };
    float x=w*.5f-200;
    tab(x,110,L"Catálogo",HitKind::NavHome,page_==Page::Home);
    tab(x+118,154,L"Mis widgets · "+std::to_wstring(activeCount),HitKind::NavActiveWidgets,
        page_==Page::ActiveWidgets || page_==Page::EditWidget);
    tab(x+280,125,L"Escritorios",HitKind::NavDesktops,page_==Page::Desktops);
    tab(w-160,130,L"Configuración",HitKind::NavSettings,page_==Page::Settings);
}

void WidgetManagerWindow::DrawWallpaperBanner(ID2D1HwndRenderTarget* rt, float left, float right, float y, float bannerH) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, arrowBg, arrowHov, border, whiteBrush, pillBg, pillHov, indicatorOff, indicatorOn, activeBadgeBg, activeDot, pillOutlineBg;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.067f, 0.086f, 0.118f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.26f, 0.33f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.76f, 0.82f, 0.88f, 0.72f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.62f), arrowBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.90f), arrowHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.75f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), whiteBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.067f, 0.086f, 0.118f, 0.94f), pillBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.14f, 0.18f, 0.24f, 1.0f), pillHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.067f, 0.086f, 0.118f, 0.22f), indicatorOff.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.067f, 0.086f, 0.118f, 0.95f), indicatorOn.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.56f, 0.40f, 0.16f), activeBadgeBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.04f, 0.46f, 0.32f, 1.0f), activeDot.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.72f), pillOutlineBg.GetAddressOf());

    auto badgeFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_BOLD, 25.0f);
    auto subFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 12.5f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER);

    // Side navigation arrows (< and >) flanking the banner
    const float arrowW = 32.0f;
    const float arrowH = 60.0f;
    const float arrowTop = y + (bannerH - arrowH) * 0.5f;
    const D2D1_RECT_F prevRect = D2D1::RectF(left, arrowTop, left + arrowW, arrowTop + arrowH);
    const D2D1_RECT_F nextRect = D2D1::RectF(right - arrowW, arrowTop, right, arrowTop + arrowH);

    auto drawArrowBtn = [&](const D2D1_RECT_F& r, bool isNext, HitKind kind) {
        const bool isHov = (hoveredKind_ == kind);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 12.0f, 12.0f), isHov ? arrowHov.Get() : arrowBg.Get());
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = (r.top + r.bottom) * 0.5f;
        const float dx = isNext ? 5.0f : -5.0f;
        rt->DrawLine(D2D1::Point2F(cx - dx, cy - 10.0f), D2D1::Point2F(cx + dx, cy), textMain.Get(), 2.4f);
        rt->DrawLine(D2D1::Point2F(cx + dx, cy), D2D1::Point2F(cx - dx, cy + 10.0f), textMain.Get(), 2.4f);
        hitRegions_.push_back({ r, kind, 0, 0 });
    };

    if (wallpapers_.size() > 1) {
        drawArrowBtn(prevRect, false, HitKind::WallpaperPrev);
        drawArrowBtn(nextRect, true, HitKind::WallpaperNext);
    }

    const float bLeft = left + arrowW + 12.0f;
    const float bRight = right - arrowW - 12.0f;
    bannerRect_ = D2D1::RectF(bLeft, y, bRight, y + bannerH);
    const float bw = bannerRect_.right - bannerRect_.left;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(bannerRect_, 20.0f, 20.0f);

    rt->FillRoundedRectangle(rr, cardBg.Get());

    auto drawBitmapCover = [&](ID2D1Bitmap* bmp, const D2D1_RECT_F& dstRect) {
        if (!bmp) return;
        const D2D1_SIZE_F bs = bmp->GetSize();
        const float dw = dstRect.right - dstRect.left;
        const float dh = dstRect.bottom - dstRect.top;
        if (bs.width <= 0.0f || bs.height <= 0.0f || dw <= 0.0f || dh <= 0.0f) return;
        const float bmpAspect = bs.width / bs.height;
        const float dstAspect = dw / dh;
        D2D1_RECT_F src{ 0.0f, 0.0f, bs.width, bs.height };
        if (bmpAspect > dstAspect) {
            const float cropW = bs.height * dstAspect;
            src.left = (bs.width - cropW) * 0.5f;
            src.right = src.left + cropW;
        } else if (bmpAspect < dstAspect) {
            const float cropH = bs.width / dstAspect;
            src.top = (bs.height - cropH) * 0.5f;
            src.bottom = src.top + cropH;
        }
        rt->DrawBitmap(bmp, dstRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
    };

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.GetAddressOf());
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    Microsoft::WRL::ComPtr<ID2D1Layer> layer;
    bool clipped = false;
    if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(rr, clipGeom.GetAddressOf())) &&
        SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
        rt->PushLayer(D2D1::LayerParameters(bannerRect_, clipGeom.Get()), layer.Get());
        clipped = true;
    }

    const bool hasWallpapers = !wallpapers_.empty();
    const int curIdx = hasWallpapers ? std::clamp(wallpaperIndex_, 0, static_cast<int>(wallpapers_.size()) - 1) : 0;
    ID2D1Bitmap* curBmp = hasWallpapers ? GetPreviewImageBitmap(rt, wallpapers_[curIdx].path) : nullptr;

    if (hasWallpapers && std::abs(wallpaperSlideOffset_) > 0.001f &&
        prevWallpaperIndex_ >= 0 && prevWallpaperIndex_ < static_cast<int>(wallpapers_.size()) &&
        prevWallpaperIndex_ != curIdx) {
        ID2D1Bitmap* prevBmp = GetPreviewImageBitmap(rt, wallpapers_[prevWallpaperIndex_].path);
        const float curShift = wallpaperSlideOffset_ * bw;
        const float prevShift = (wallpaperSlideOffset_ > 0.0f ? (wallpaperSlideOffset_ - 1.0f) : (wallpaperSlideOffset_ + 1.0f)) * bw;
        drawBitmapCover(prevBmp, D2D1::RectF(bannerRect_.left + prevShift, bannerRect_.top, bannerRect_.right + prevShift, bannerRect_.bottom));
        drawBitmapCover(curBmp, D2D1::RectF(bannerRect_.left + curShift, bannerRect_.top, bannerRect_.right + curShift, bannerRect_.bottom));
    } else if (curBmp) {
        drawBitmapCover(curBmp, bannerRect_);
    }

    // Smooth frosted misty-slate gradient scrim on the left so ink text stays sharp over any wallpaper
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stops;
    const D2D1_GRADIENT_STOP gradStops[] = {
        { 0.00f, D2D1::ColorF(0.86f, 0.90f, 0.94f, 0.92f) },
        { 0.48f, D2D1::ColorF(0.80f, 0.85f, 0.90f, 0.64f) },
        { 1.00f, D2D1::ColorF(0.75f, 0.81f, 0.87f, 0.08f) }
    };
    if (SUCCEEDED(rt->CreateGradientStopCollection(gradStops, 3, stops.GetAddressOf()))) {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> scrim;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(bannerRect_.left, bannerRect_.top),
                    D2D1::Point2F(bannerRect_.right, bannerRect_.top)),
                stops.Get(),
                scrim.GetAddressOf()))) {
            rt->FillRectangle(bannerRect_, scrim.Get());
        }
    }

    const float textL = bannerRect_.left + 32.0f;
    const float textR = bannerRect_.left + bw * 0.56f;

    if (hasWallpapers) {
        const auto& entry = wallpapers_[curIdx];
        const bool isCurrent = !currentWallpaperPath_.empty() &&
            ToLowerCopy(entry.path) == ToLowerCopy(currentWallpaperPath_);

        // Top-left status badge
        const D2D1_RECT_F badgeRect = D2D1::RectF(textL, bannerRect_.top + 20.0f, textL + (isCurrent ? 186.0f : 196.0f), bannerRect_.top + 44.0f);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(badgeRect, 12.0f, 12.0f),
            isCurrent ? activeBadgeBg.Get() : pillOutlineBg.Get()
        );
        if (isCurrent) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(badgeRect.left + 13.0f, (badgeRect.top + badgeRect.bottom) * 0.5f), 4.0f, 4.0f), activeDot.Get());
            DrawTextStr(rt, L"Fondo actual de Windows", badgeFmt.Get(), D2D1::RectF(badgeRect.left + 22.0f, badgeRect.top, badgeRect.right - 8.0f, badgeRect.bottom), activeDot.Get());
        } else {
            wchar_t idxLabel[48]{};
            std::swprintf(idxLabel, 48, L"Wallpapers  ·  %d/%zu", curIdx + 1, wallpapers_.size());
            DrawTextStr(rt, idxLabel, badgeFmt.Get(), D2D1::RectF(badgeRect.left + 12.0f, badgeRect.top, badgeRect.right - 8.0f, badgeRect.bottom), textMain.Get());
        }

        // Title & Subtitle
        DrawTextStr(rt, entry.title, titleFmt.Get(), D2D1::RectF(textL, bannerRect_.top + 54.0f, textR, bannerRect_.top + 90.0f), textMain.Get());

        std::wstring subText = entry.subtitle;
        if (curBmp) {
            const D2D1_SIZE_U pxSize = curBmp->GetPixelSize();
            if (pxSize.width > 0 && pxSize.height > 0) {
                wchar_t dimBuf[64]{};
                std::swprintf(dimBuf, 64, L"  ·  %u × %u", pxSize.width, pxSize.height);
                subText += dimBuf;
            }
        }
        DrawTextStr(rt, subText, subFmt.Get(), D2D1::RectF(textL, bannerRect_.top + 94.0f, textR, bannerRect_.top + 120.0f), textSub.Get());

        // Action pills: Apply + Change folder
        const D2D1_RECT_F applyBtn = D2D1::RectF(textL, bannerRect_.top + 128.0f, textL + 146.0f, bannerRect_.top + 162.0f);
        const bool applyHov = (hoveredKind_ == HitKind::WallpaperApply);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(applyBtn, 17.0f, 17.0f),
            isCurrent ? activeBadgeBg.Get() : (applyHov ? pillHov.Get() : pillBg.Get())
        );
        DrawTextStr(
            rt,
            isCurrent ? L"✓ Fondo aplicado" : L"Aplicar fondo",
            btnFmt.Get(),
            applyBtn,
            isCurrent ? activeDot.Get() : whiteBrush.Get()
        );
        if (!isCurrent) {
            hitRegions_.push_back({ applyBtn, HitKind::WallpaperApply, 0, 0 });
        }

        const D2D1_RECT_F browseBtn = D2D1::RectF(applyBtn.right + 12.0f, bannerRect_.top + 128.0f, applyBtn.right + 174.0f, bannerRect_.top + 162.0f);
        const bool browseHov = (hoveredKind_ == HitKind::WallpaperPickFolder);
        rt->FillRoundedRectangle(D2D1::RoundedRect(browseBtn, 17.0f, 17.0f), browseHov ? arrowHov.Get() : pillOutlineBg.Get());
        DrawTextStr(rt, L"Cambiar carpeta...", btnFmt.Get(), browseBtn, textMain.Get());
        hitRegions_.push_back({ browseBtn, HitKind::WallpaperPickFolder, 0, 0 });

        // Bottom-left pagination bars (sliding window of up to 10 bars)
        const int totalCount = static_cast<int>(wallpapers_.size());
        const int maxDots = std::min(10, totalCount);
        int startIdx = 0;
        if (totalCount > maxDots) {
            startIdx = std::clamp(curIdx - maxDots / 2, 0, totalCount - maxDots);
        }
        const float barW = 28.0f;
        const float barH = 4.5f;
        const float barGap = 8.0f;
        const float barY = bannerRect_.bottom - 18.0f;
        for (int i = 0; i < maxDots; ++i) {
            const int wpIdx = startIdx + i;
            const float bx = textL + static_cast<float>(i) * (barW + barGap);
            const bool active = (wpIdx == curIdx);
            const bool barHov = (hoveredKind_ == HitKind::WallpaperSelectIndex && hoveredValue_ == wpIdx);
            const D2D1_RECT_F indRect = D2D1::RectF(bx, barY, bx + barW, barY + barH);
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(indRect, 2.25f, 2.25f),
                active ? indicatorOn.Get() : (barHov ? textSub.Get() : indicatorOff.Get())
            );
            hitRegions_.push_back({
                D2D1::RectF(bx - 2.0f, barY - 8.0f, bx + barW + 2.0f, barY + barH + 8.0f),
                HitKind::WallpaperSelectIndex,
                0,
                wpIdx
            });
        }
    } else {
        const bool hasFolder = !wallpaperFolder_.empty();
        DrawTextStr(
            rt,
            hasFolder ? L"Carpeta sin imágenes compatibles" : L"Carpeta de wallpapers no configurada",
            titleFmt.Get(),
            D2D1::RectF(textL, bannerRect_.top + 52.0f, textR + 60.0f, bannerRect_.top + 88.0f),
            textMain.Get()
        );
        const std::wstring emptySubText = hasFolder
            ? (L"No se encontraron imágenes (.jpg, .png, .bmp) en: " + wallpaperFolder_)
            : L"Selecciona una carpeta de wallpapers en Settings (o aquí) para mostrar tus fondos.";
        DrawTextStr(rt, emptySubText, subFmt.Get(), D2D1::RectF(textL, bannerRect_.top + 92.0f, textR + 60.0f, bannerRect_.top + 130.0f), textSub.Get());
        const D2D1_RECT_F browseBtn = D2D1::RectF(textL, bannerRect_.top + 138.0f, textL + 216.0f, bannerRect_.top + 174.0f);
        const bool browseHov = (hoveredKind_ == HitKind::WallpaperPickFolder);
        rt->FillRoundedRectangle(D2D1::RoundedRect(browseBtn, 18.0f, 18.0f), browseHov ? pillHov.Get() : pillBg.Get());
        DrawTextStr(rt, hasFolder ? L"Cambiar carpeta de wallpapers..." : L"Elegir carpeta de wallpapers...", btnFmt.Get(), browseBtn, whiteBrush.Get());
        hitRegions_.push_back({ browseBtn, HitKind::WallpaperPickFolder, 0, 0 });
    }

    if (clipped) {
        rt->PopLayer();
    }
    rt->DrawRoundedRectangle(rr, border.Get(), 1.2f);
}

void WidgetManagerWindow::DrawHomePage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const ClockTimeSnapshot& time,
    const MediaSnapshot& media
) {
    using namespace D2D1;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> ink;
    rt->CreateSolidColorBrush(ColorF(kText),&ink);
    auto color=[&](UINT32 rgb){ ink->SetColor(ColorF(rgb)); return ink.Get(); };
    auto title=MakeTextFmt(dwriteFactory_,L"Segoe UI Variable Display",DWRITE_FONT_WEIGHT_SEMI_BOLD,24);
    auto label=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,15);
    auto plus=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_MEDIUM,21,DWRITE_TEXT_ALIGNMENT_CENTER);
    auto hint=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_NORMAL,13);
    const float left=x0+30,right=x0+w-30,gap=16;
    const int columns=right-left>=1980 ? 8 : 4;
    const float width=(right-left+gap)/columns-gap;
    float y=kTopNavHeight+22-scrollY_;
    auto heading=[&](const wchar_t* text) {
        DrawTextStr(rt,text,title.Get(),RectF(left,y,right,y+34),color(kText));
        y+=50;
    };
    constexpr float bannerHeight = 216.f;
    DrawWallpaperBanner(rt, left, right, y, bannerHeight);
    y += bannerHeight + 26.f;
    heading(L"Explorar widgets");
    DrawTextStr(rt,L"Elige una tarjeta para añadirla y personalizarla.",hint.Get(),RectF(left,y-15,right,y+8),color(kMuted));
    y+=26;
    struct Entry { const wchar_t* name; HitKind kind; int style; };
    constexpr Entry entries[]={
        {L"Reloj",HitKind::AddWithStyle,0},{L"Música",HitKind::AddMusicWidget,0},
        {L"Sistema",HitKind::AddWithStyle,6},{L"Volumen",HitKind::AddVolumeWidget,8},
        {L"Clima",HitKind::AddWithStyle,7},{L"Calendario",HitKind::AddCalendarWidget,0},
        {L"Imagen",HitKind::AddImageWidget,0},{L"Acceso directo",HitKind::AddAppWidget,0},
        {L"Esfera",HitKind::AddWithStyle,5},{L"Analógico",HitKind::AddWithStyle,1},
        {L"Split",HitKind::AddWithStyle,2},{L"Anillo",HitKind::AddWithStyle,3},
        {L"Split XL",HitKind::AddWithStyle,4},{L"Split claro",HitKind::AddMusicWidget,1},
        {L"Panorámico",HitKind::AddMusicWidget,2},{L"Color de portada",HitKind::AddMusicWidget,3}
    };
    auto group=[&](int start,int count) {
        for(int i=0;i<count;i++) {
            auto e=entries[start+i];
            float x=left+(i%columns)*(width+gap), top=y+(i/columns)*193.f;
            if(top+177<kTopNavHeight || top>h) continue;
            bool hover=hoveredKind_==e.kind && hoveredValue_==e.style;
            auto rect=RectF(x,top,x+width,top+177);
            auto box=RoundedRect(rect,17,17);
            ink->SetColor(ColorF(hover?kHover:kSurface,hover?.91f:.74f));
            rt->FillRoundedRectangle(box,ink.Get());
            rt->DrawRoundedRectangle(box,color(hover?kAccent:kLine),1);
            float cx=x+width*.5f,cy=top+69;
            ClockConfig cfg{};
            cfg.style=static_cast<ClockStyle>(e.style);
            cfg.showBorder=false;
            cfg.accentRgb=cfg.style>=ClockStyle::Dial?0x424453:0xB7BEFF;
            float aspect=1;
            if(e.kind==HitKind::AddMusicWidget) {
                cfg.kind=WidgetKind::Music;
                cfg.musicStyle=static_cast<MusicStyle>(e.style);
                cfg.gridCols=4;
                aspect=1.95f;
            } else if(e.kind==HitKind::AddVolumeWidget) {
                cfg.gridCols=1;
                aspect=.43f;
            } else if(e.kind==HitKind::AddWithStyle) {
                if(cfg.style==ClockStyle::Weather) { cfg.gridCols=4; aspect=2; }
                if(cfg.style==ClockStyle::Batteries) cfg.gridCols=3;
                if(cfg.style==ClockStyle::SplitXL) { cfg.gridCols=3; cfg.gridRows=1; aspect=2.5f; }
                if(cfg.style==ClockStyle::Minimal) aspect=1.35f;
            } else if(e.kind==HitKind::AddCalendarWidget) aspect=1.25f;
            float ph=std::min(116.f,(width-32)/aspect),pw=ph*aspect;
            auto b=RectF(cx-pw/2,cy-ph/2,cx+pw/2,cy+ph/2);
            if(e.kind==HitKind::AddMusicWidget) {
                // Lay out at desktop size so minimum control sizes scale with the thumbnail.
                D2D1_MATRIX_3X2_F previous;
                rt->GetTransform(&previous);
                float ratio=pw/390.f;
                rt->SetTransform(Matrix3x2F::Scale(ratio,ratio)*Matrix3x2F::Translation(b.left,b.top)*previous);
                MusicWidget::DrawMusicCard(rt,dwriteFactory_,RectF(0,0,390,ph/ratio),cfg,media,
                    previewArtBitmap_.Get(),previewBlurredBitmap_.Get(),0,false,false,false,0);
                rt->SetTransform(previous);
            } else if(e.kind==HitKind::AddCalendarWidget)
                CalendarWidget::DrawCalendarCard(rt,dwriteFactory_,b,cfg,false,false,false);
            else if(e.kind==HitKind::AddImageWidget || e.kind==HitKind::AddAppWidget) {
                auto icon=MakeTextFmt(dwriteFactory_,L"Segoe MDL2 Assets",DWRITE_FONT_WEIGHT_NORMAL,37,DWRITE_TEXT_ALIGNMENT_CENTER);
                auto tile=RectF(cx-39,cy-39,cx+39,cy+39);
                rt->FillRoundedRectangle(RoundedRect(tile,20,20),color(0x373A50));
                DrawTextStr(rt,e.kind==HitKind::AddImageWidget?L"\uEB9F":L"\uE8A7",icon.Get(),tile,color(kAccent));
            } else ClockWidget::DrawClockCard(rt,dwriteFactory_,b,cfg,time,false,false,false);
            DrawTextStr(rt,e.name,label.Get(),RectF(x+18,top+132,rect.right-44,top+168),color(kText));
            rt->FillEllipse(Ellipse({rect.right-29,top+150},13,13),color(hover?kAccent:0x383B4A));
            DrawTextStr(rt,L"+",plus.Get(),RectF(rect.right-42,top+135,rect.right-16,top+163),color(hover?kSurface:kAccent));
            hitRegions_.push_back({rect,e.kind,0,e.style});
        }
        y+=((count+columns-1)/columns)*193.f+12;
    };
    group(0,8);
    heading(L"Estilos de reloj y música");
    group(8,8);
    maxScrollY_=std::max(0.f,y+scrollY_-h);
    scrollY_=std::clamp(scrollY_,0.f,maxScrollY_);
}

void WidgetManagerWindow::DrawActiveWidgetsPage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const std::vector<ClockConfig>& widgets,
    const ClockTimeSnapshot& time,
    const MediaSnapshot& media
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, cardHov, border, accent, danger, btnBg, btnHov, whiteBrush, stageBg;
    rt->CreateSolidColorBrush(D2D1::ColorF(kText), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kMuted), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kSurface, .76f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kHover), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kLine), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kAccent), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFF98A5u), danger.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0x53598Fu), btnBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0x646BB2u), btnHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), whiteBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0x303139u, .78f), stageBg.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto subFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 12.5f);
    auto nameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
    auto sizeBadgeFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float padX = 28.0f;
    const float left = x0 + padX;
    const float right = x0 + w - padX;
    const float contentW = right - left;

    float y = kTopNavHeight + 22.0f - scrollY_;
    DrawTextStr(rt, L"Mis widgets", titleFmt.Get(), D2D1::RectF(left, y, right - 160.0f, y + 32.0f), textMain.Get());

    const D2D1_RECT_F goHomeBtn = D2D1::RectF(right - 150.0f, y + 2.0f, right, y + 34.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(goHomeBtn, 16.0f, 16.0f), hoveredKind_ == HitKind::GoHome ? btnHov.Get() : btnBg.Get());
    DrawTextStr(rt, L"+ Añadir widget", btnFmt.Get(), goHomeBtn, whiteBrush.Get());
    hitRegions_.push_back({ goHomeBtn, HitKind::GoHome, 0, 0 });

    y += 34.0f;
    DrawTextStr(rt, L"Mostrados según el tamaño real de cada widget en la cuadrícula. Haz click para editar.", subFmt.Get(), D2D1::RectF(left, y, right, y + 22.0f), textSub.Get());
    y += 34.0f;

    if (widgets.empty()) {
        const D2D1_RECT_F emptyBox = D2D1::RectF(left, y + 28.0f, right, y + 256.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(emptyBox, 16.0f, 16.0f), cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(emptyBox, 16.0f, 16.0f), border.Get(), 1.0f);

        auto emptyTitle = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
        auto emptySub = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 13.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawTextStr(rt, L"No tienes widgets activos en el escritorio", emptyTitle.Get(), D2D1::RectF(emptyBox.left, emptyBox.top + 64.0f, emptyBox.right, emptyBox.top + 96.0f), textMain.Get());
        DrawTextStr(rt, L"Elige tu primer widget en el catálogo.", emptySub.Get(), D2D1::RectF(emptyBox.left, emptyBox.top + 96.0f, emptyBox.right, emptyBox.top + 124.0f), textSub.Get());

        const float btnW = 160.0f;
        const float cx = (emptyBox.left + emptyBox.right) * 0.5f;
        const D2D1_RECT_F cta = D2D1::RectF(cx - btnW * 0.5f, emptyBox.top + 144.0f, cx + btnW * 0.5f, emptyBox.top + 180.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(cta, 18.0f, 18.0f), btnBg.Get());
        DrawTextStr(rt, L"Ver catálogo", btnFmt.Get(), cta, whiteBrush.Get());
        hitRegions_.push_back({ cta, HitKind::GoHome, 0, 0 });
        maxScrollY_ = 0.0f;
        scrollY_ = 0.0f;
        return;
    }

    const SIZE cellSize = callbacks_.getCellSize ? callbacks_.getCellSize() : SIZE{ 76, 98 };
    const float cellW = std::max(48.0f, static_cast<float>(cellSize.cx));
    const float cellH = std::max(48.0f, static_cast<float>(cellSize.cy));
    const float unitScale = 68.0f / std::max(cellW, cellH);

    const float gap = 16.0f;
    const float cardPad = 14.0f;
    const float footerH = 42.0f;
    float curX = left;
    float curY = y;
    float rowMaxH = 0.0f;

    for (std::size_t i = 0; i < widgets.size(); ++i) {
        const auto& item = widgets[i];
        const int cols = std::max(1, item.gridCols);
        const int rows = std::max(1, item.gridRows);

        float prevW = cellW * static_cast<float>(cols) * unitScale;
        float prevH = cellH * static_cast<float>(rows) * unitScale;
        const float maxAllowedPrevW = contentW - cardPad * 2.0f;
        if (prevW > maxAllowedPrevW && prevW > 1.0f) {
            const float shrink = maxAllowedPrevW / prevW;
            prevW *= shrink;
            prevH *= shrink;
        }

        const float cardW = std::clamp(prevW + cardPad * 2.0f, 152.0f, contentW);
        const float cardH = std::max(132.0f, prevH + cardPad + 8.0f + footerH);

        if (curX > left + 0.5f && curX + cardW > right + 0.5f) {
            curX = left;
            curY += rowMaxH + gap;
            rowMaxH = 0.0f;
        }

        const D2D1_RECT_F cRect = D2D1::RectF(curX, curY, curX + cardW, curY + cardH);
        const bool isHov = (hoveredKind_ == HitKind::OpenEditWidget && hoveredId_ == item.id);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sizeBadgeBg;
        rt->CreateSolidColorBrush(
            isHov ? D2D1::ColorF(0x535979u) : D2D1::ColorF(0x383B49u),
            sizeBadgeBg.GetAddressOf()
        );

        rt->FillRoundedRectangle(D2D1::RoundedRect(cRect, 16.0f, 16.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(cRect, 16.0f, 16.0f), isHov ? accent.Get() : border.Get(), isHov ? 1.5f : 1.0f);

        // Subtle inner stage for preview
        const float stageTop = cRect.top + 10.0f;
        const float stageBot = cRect.bottom - footerH;
        const D2D1_RECT_F innerStage = D2D1::RectF(cRect.left + 10.0f, stageTop, cRect.right - 10.0f, stageBot);
        rt->FillRoundedRectangle(D2D1::RoundedRect(innerStage, 10.0f, 10.0f), stageBg.Get());

        const float prevCenterX = (innerStage.left + innerStage.right) * 0.5f;
        const float prevCenterY = (innerStage.top + innerStage.bottom) * 0.5f;
        const D2D1_RECT_F prevBounds = D2D1::RectF(
            prevCenterX - prevW * 0.5f,
            prevCenterY - prevH * 0.5f,
            prevCenterX + prevW * 0.5f,
            prevCenterY + prevH * 0.5f
        );

        if (item.kind == WidgetKind::Music) {
            MusicWidget::DrawMusicCard(
                rt, dwriteFactory_, prevBounds, item,
                media,
                media.hasSession ? previewArtBitmap_.Get() : nullptr,
                media.hasSession ? previewBlurredBitmap_.Get() : nullptr,
                0, false, false, false, 0.0f
            );
        } else if (item.kind == WidgetKind::Image) {
            ImageWidget::DrawImageCard(
                rt, dwriteFactory_, prevBounds, item,
                GetPreviewImageBitmap(rt, item.imagePath),
                false, false, false
            );
        } else if (item.kind == WidgetKind::Calendar) {
            CalendarWidget::DrawCalendarCard(rt, dwriteFactory_, prevBounds, item, false, false, false);
        } else if (item.kind == WidgetKind::App) {
            AppWidget::DrawAppCard(
                rt, dwriteFactory_, prevBounds, item,
                GetPreviewAppIconBitmap(rt, item),
                false, false, false
            );
        } else {
            ClockWidget::DrawClockCard(rt, dwriteFactory_, prevBounds, item, time, false, false, false);
        }

        // Footer: Widget name + size badge (cols×rows)
        const float footY = cRect.bottom - footerH + 6.0f;
        wchar_t szBadge[24]{};
        std::swprintf(szBadge, 24, L"%d×%d", cols, rows);
        const float badgeW = 42.0f;
        const D2D1_RECT_F badgeRect = D2D1::RectF(cRect.right - 12.0f - badgeW, footY + 4.0f, cRect.right - 12.0f, footY + 24.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(badgeRect, 8.0f, 8.0f), sizeBadgeBg.Get());
        DrawTextStr(rt, szBadge, sizeBadgeFmt.Get(), badgeRect, isHov ? whiteBrush.Get() : textMain.Get());

        DrawTextStr(rt, item.name, nameFmt.Get(), D2D1::RectF(cRect.left + 12.0f, footY, badgeRect.left - 8.0f, footY + 28.0f), textMain.Get());

        hitRegions_.push_back({ cRect, HitKind::OpenEditWidget, item.id, 0 });

        // Quick delete × at top-right corner
        const D2D1_RECT_F delRect = D2D1::RectF(cRect.right - 30.0f, cRect.top + 6.0f, cRect.right - 6.0f, cRect.top + 30.0f);
        const bool delHov = (hoveredKind_ == HitKind::DeleteWidget && hoveredId_ == item.id);
        DrawTextStr(rt, L"×", nameFmt.Get(), delRect, delHov ? danger.Get() : textSub.Get());
        hitRegions_.push_back({ delRect, HitKind::DeleteWidget, item.id, 0 });

        curX += cardW + gap;
        rowMaxH = std::max(rowMaxH, cardH);
    }

    const float totalHeight = (curY + scrollY_) + rowMaxH + 26.0f;
    maxScrollY_ = std::max(0.0f, totalHeight - h);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScrollY_);
}

void WidgetManagerWindow::DrawDesktopsPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, cardHov, border, accent, danger, whiteBrush, primaryBtn;
    rt->CreateSolidColorBrush(D2D1::ColorF(kText), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kMuted), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kSurface, .76f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kHover), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kLine), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kAccent), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFF98A5u), danger.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), whiteBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0x53598Fu), primaryBtn.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto nameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f);
    auto descFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 12.0f);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float left = x0 + 28.0f;
    const float right = x0 + w - 28.0f;
    const float topY = kTopNavHeight + 22.0f;
    DrawTextStr(rt, L"Escritorios", titleFmt.Get(), D2D1::RectF(left, topY, right - 320.0f, topY + 34.0f), textMain.Get());
    DrawTextStr(rt, L"Guarda, aplica, exporta o importa configuraciones completas de widgets.", descFmt.Get(), D2D1::RectF(left, topY + 36.0f, right - 320.0f, topY + 58.0f), textSub.Get());

    auto drawTopButton = [&](float bx, float width, const wchar_t* label, HitKind kind, bool primary) {
        const D2D1_RECT_F rect = D2D1::RectF(bx, topY + 4.0f, bx + width, topY + 42.0f);
        const bool hovered = hoveredKind_ == kind;
        rt->FillRoundedRectangle(D2D1::RoundedRect(rect, 19.0f, 19.0f), primary ? (hovered ? accent.Get() : primaryBtn.Get()) : (hovered ? cardHov.Get() : cardBg.Get()));
        DrawTextStr(rt, label, btnFmt.Get(), rect, primary ? whiteBrush.Get() : textMain.Get());
        hitRegions_.push_back({ rect, kind, 0, 0 });
    };
    drawTopButton(right - 304.0f, 150.0f, L"+ Guardar diseño", HitKind::SaveDesktop, true);
    drawTopButton(right - 142.0f, 142.0f, L"Importar .rar", HitKind::ImportDesktop, false);

    const auto designs = callbacks_.getDesktopDesigns ? callbacks_.getDesktopDesigns() : std::vector<DesktopDesign>{};
    const float firstY = topY + 76.0f;
    const float rowHeight = 100.0f;
    const float cardHeight = 88.0f;
    for (std::size_t i = 0; i < designs.size(); ++i) {
        const float y = firstY + static_cast<float>(i) * rowHeight - scrollY_;
        if (y + cardHeight < topY + 60.0f || y > h) {
            continue;
        }
        const auto& design = designs[i];
        const D2D1_RECT_F card = D2D1::RectF(left, y, right, y + cardHeight);
        const bool rowHovered = hoveredId_ == static_cast<std::uint32_t>(i + 1);
        rt->FillRoundedRectangle(D2D1::RoundedRect(card, 16.0f, 16.0f), rowHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 16.0f, 16.0f), rowHovered ? accent.Get() : border.Get(), 1.1f);

        const float buttonsWidth = 294.0f;
        const float infoRight = right - buttonsWidth - 20.0f;
        DrawTextStr(rt, design.name, nameFmt.Get(), D2D1::RectF(left + 20.0f, y + 16.0f, infoRight, y + 40.0f), textMain.Get());
        const std::wstring count = std::to_wstring(design.widgetCount) +
            (design.widgetCount == 1 ? L" widget guardado" : L" widgets guardados");
        DrawTextStr(rt, count, descFmt.Get(), D2D1::RectF(left + 20.0f, y + 44.0f, infoRight, y + 66.0f), textSub.Get());

        auto drawAction = [&](float bx, float width, const wchar_t* label, HitKind kind, ID2D1Brush* fg, bool primary) {
            const D2D1_RECT_F rect = D2D1::RectF(bx, y + 26.0f, bx + width, y + 62.0f);
            const bool hovered = hoveredKind_ == kind && hoveredId_ == static_cast<std::uint32_t>(i + 1);
            rt->FillRoundedRectangle(D2D1::RoundedRect(rect, 18.0f, 18.0f), primary ? (hovered ? accent.Get() : primaryBtn.Get()) : (hovered ? cardHov.Get() : cardBg.Get()));
            DrawTextStr(rt, label, btnFmt.Get(), rect, primary ? whiteBrush.Get() : fg);
            hitRegions_.push_back({ rect, kind, static_cast<std::uint32_t>(i + 1), 0, design.name });
        };
        const float actionX = right - buttonsWidth - 14.0f;
        drawAction(actionX, 100.0f, L"Aplicar", HitKind::ApplyDesktop, textMain.Get(), true);
        drawAction(actionX + 108.0f, 94.0f, L"Exportar", HitKind::ExportDesktop, textMain.Get(), false);
        drawAction(actionX + 210.0f, 84.0f, L"Borrar", HitKind::DeleteDesktop, danger.Get(), false);
    }

    if (designs.empty()) {
        DrawTextStr(rt, L"Todavía no hay diseños guardados. Guarda la distribución actual para crear uno.",
            descFmt.Get(), D2D1::RectF(left, firstY + 18.0f, right, firstY + 56.0f), textSub.Get());
    }

    maxScrollY_ = std::max(0.0f, firstY + static_cast<float>(designs.size()) * rowHeight + 20.0f - h);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScrollY_);
}

void WidgetManagerWindow::DrawEditWidgetPage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const ClockConfig& selected,
    const ClockTimeSnapshot& time,
    const MediaSnapshot& media
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stageBg, dotBrush, cardBg, cardHov, border, accent, textMain, textSub, dangerBg, dangerText;
    rt->CreateSolidColorBrush(D2D1::ColorF(0x303139u, .78f), stageBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), dotBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kSurface, .76f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kHover), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kLine), border.GetAddressOf());
    const bool hasAccent = (selected.kind == WidgetKind::Clock);
    const bool isCalendar = (selected.kind == WidgetKind::Calendar);
    const bool isSplitXL = hasAccent && selected.style == ClockStyle::SplitXL;
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFFu), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kText), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kMuted), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.22f, 0.30f, 0.18f), dangerBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFF98A5u), dangerText.GetAddressOf());

    const bool isMusic = (selected.kind == WidgetKind::Music);
    const bool isImage = (selected.kind == WidgetKind::Image);
    const bool isApp = (selected.kind == WidgetKind::App);
    const float pad = 30.0f;
    const float left = x0+w*.52f;
    const float right = x0 + w - pad;
    const float contentW = right - left;

    auto backFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 12.5f);
    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto valFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 20.0f);

    using namespace D2D1;
    if (quick_) {
        textMain->SetColor(ColorF(0xFFFFFFu));
        textSub->SetColor(ColorF(0xECEEF6u));
        accent->SetColor(ColorF(0xFFFFFFu));
        stageBg->SetColor(ColorF(0x171920u));
        cardBg->SetColor(ColorF(0x25262Du,.76f));
        cardHov->SetColor(ColorF(0x393D49u));
        border->SetColor(ColorF(0xFFFFFFu,.23f));
        dangerText->SetColor(ColorF(0xFFD2D9u));
        dangerBg->SetColor(ColorF(0x611D2Eu,.84f));
    }
    const float topBar=quick_ ? pickerBounds_.top : kTopNavHeight;
    const auto backRect=quick_ ? RectF(right-94,topBar+24,right,topBar+60)
        : RectF(left,topBar+26,left+108,topBar+60);
    if (quick_) {
        rt->FillRoundedRectangle(RoundedRect(backRect,10,10),hoveredKind_==HitKind::BackToActive?cardHov.Get():cardBg.Get());
        DrawTextStr(rt,L"Listo  ✓",lblFmt.Get(),backRect,textMain.Get());
    } else DrawTextStr(rt,L"‹   Volver",backFmt.Get(),backRect,hoveredKind_==HitKind::BackToActive?accent.Get():textSub.Get());
    hitRegions_.push_back({backRect,HitKind::BackToActive,0,0});
    DrawTextStr(rt,selected.name,titleFmt.Get(),quick_ ? RectF(left,backRect.top,right-108,backRect.bottom)
        : RectF(left,backRect.bottom+9,right,backRect.bottom+46),textMain.Get());
    if (quick_) DrawTextStr(rt,L"Los cambios se guardan automáticamente",backFmt.Get(),
        RectF(left,backRect.bottom+3,right,backRect.bottom+32),textSub.Get());
    const float side=std::min(left-x0-76,h-kTopNavHeight-64);
    const float centerX=x0+(left-x0)*.5f;
    const float centerY=(h+topBar)*.5f;
    const auto stageRect=RectF(centerX-side/2,centerY-side/2,centerX+side/2,centerY+side/2);
    if (!quick_) {
    rt->FillRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), stageBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), border.Get(), 1.0f);

    for(float gx=stageRect.left+22;gx<stageRect.right-15;gx+=22) {
        for(float gy=stageRect.top+76;gy<stageRect.bottom-49;gy+=22) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), 1.0f, 1.0f), dotBrush.Get());
        }
    }

    }
    SIZE cellSize = callbacks_.getCellSize ? callbacks_.getCellSize() : SIZE{ 76, 98 };
    const float rawW = static_cast<float>(std::max<LONG>(48, cellSize.cx) * selected.gridCols);
    const float rawH = static_cast<float>(std::max<LONG>(48, cellSize.cy) * selected.gridRows);
    auto styleName = isMusic ? MusicStyleName(selected.musicStyle) :
        hasAccent ? ClockStyleName(selected.style) : isCalendar ? L"Calendario" : isApp ? L"Acceso directo" : L"Imagen";
    auto styleFmt=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,16,DWRITE_TEXT_ALIGNMENT_CENTER);
    auto header=RectF(stageRect.left+64,stageRect.top+14,stageRect.right-64,stageRect.top+56);
    DrawTextStr(rt,styleName,styleFmt.Get(),header,textMain.Get());
    if (isMusic || (hasAccent && selected.style<=ClockStyle::Dial)) {
        int n=isMusic?4:6;
        int current=isMusic?int(selected.musicStyle):int(selected.style);
        auto kind=isMusic?HitKind::MusicStyleOption:HitKind::StyleOption;
        auto arrowFmt=MakeTextFmt(dwriteFactory_,L"Segoe UI",DWRITE_FONT_WEIGHT_MEDIUM,23,DWRITE_TEXT_ALIGNMENT_CENTER);
        for(int d:{-1,1}) {
            int next=(current+n+d)%n;
            float x=d<0?stageRect.left+36:stageRect.right-36;
            auto rect=RectF(x-19,header.top+2,x+19,header.bottom-2);
            bool hot=hoveredKind_==kind && hoveredValue_==next;
            rt->FillEllipse(Ellipse({x,header.top+21},18,18),hot?accent.Get():cardBg.Get());
            DrawTextStr(rt,d<0?L"‹":L"›",arrowFmt.Get(),rect,hot?stageBg.Get():textMain.Get());
            hitRegions_.push_back({rect,kind,selected.id,next});
        }
    }
    auto dims=std::to_wstring(selected.gridCols)+L" × "+std::to_wstring(selected.gridRows);
    DrawTextStr(rt,dims,lblFmt.Get(),RectF(stageRect.left,stageRect.bottom-48,stageRect.right,stageRect.bottom-12),textSub.Get());
    const float maxPrevW=side*.79f, maxPrevH=side-155;
    const float prevScale=std::min(1.5f,std::min(maxPrevW/rawW,maxPrevH/rawH));
    const float prevW = rawW * prevScale;
    const float prevH = rawH * prevScale;
    const float stageCX = (stageRect.left + stageRect.right) * 0.5f;
    const float stageCY = (stageRect.top + stageRect.bottom) * 0.5f;
    const D2D1_RECT_F prevBounds = D2D1::RectF(stageCX - prevW * 0.5f, stageCY - prevH * 0.5f, stageCX + prevW * 0.5f, stageCY + prevH * 0.5f);

    if (isMusic) {
        MusicWidget::DrawMusicCard(rt, dwriteFactory_, prevBounds, selected, media, previewArtBitmap_.Get(), previewBlurredBitmap_.Get(), 0, false, false, false, 0.0f);
    } else if (isImage) {
        ImageWidget::DrawImageCard(
            rt, dwriteFactory_, prevBounds, selected,
            GetPreviewImageBitmap(rt_.Get(), selected.imagePath),
            false, false, false
        );
    } else if (isCalendar) {
        CalendarWidget::DrawCalendarCard(rt, dwriteFactory_, prevBounds, selected, false, false, false);
    } else if (isApp) {
        AppWidget::DrawAppCard(rt, dwriteFactory_, prevBounds, selected, GetPreviewAppIconBitmap(rt, selected), false, false, false);
    } else {
        ClockWidget::DrawClockCard(rt, dwriteFactory_, prevBounds, selected, time, false, false, false);
    }

    float y=topBar+(quick_?115:131);
    if (isApp || isImage) {
        DrawTextStr(rt,isApp?L"ACCESO DIRECTO E ICONO":L"IMAGEN Y AJUSTE",secFmt.Get(),RectF(left,y,right,y+18),textSub.Get());
        y+=24;
    }

    if (isApp) {
        const std::wstring targetName = ImageWidget::FileNameFromPath(selected.appTargetPath);
        const std::wstring iconName = ImageWidget::FileNameFromPath(selected.appIconImagePath);
        auto fileNameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 11.5f);
        DrawTextStr(rt, selected.appTargetPath.empty() ? L"Sin acceso directo: arrastra un .lnk sobre el widget."
                                                       : L"Aplicación: " + targetName,
            fileNameFmt.Get(), D2D1::RectF(left, y, right, y + 20.0f), textSub.Get());
        const float gap = 10.0f;
        const float buttonW = (contentW - gap * 2.0f) / 3.0f;
        const D2D1_RECT_F shortcutRect = D2D1::RectF(left, y + 24.0f, left + buttonW, y + 58.0f);
        const D2D1_RECT_F iconRect = D2D1::RectF(shortcutRect.right + gap, y + 24.0f, shortcutRect.right + gap + buttonW, y + 58.0f);
        const D2D1_RECT_F clearIconRect = D2D1_RECT_F{ iconRect.right + gap, y + 24.0f, right, y + 58.0f };
        const HitKind appKinds[] = { HitKind::PickAppShortcut, HitKind::PickAppIcon, HitKind::ClearAppIcon };
        const wchar_t* appLabels[] = { L"Cambiar acceso...", L"Icono PNG/JPG...", L"Icono original" };
        const bool appEnabled[] = { true, true, !selected.appIconImagePath.empty() };
        const D2D1_RECT_F appButtons[] = { shortcutRect, iconRect, clearIconRect };
        for (int i = 0; i < 3; ++i) {
            const bool isHov = hoveredKind_ == appKinds[i];
            rt->FillRoundedRectangle(D2D1::RoundedRect(appButtons[i], 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
            DrawTextStr(rt, appLabels[i], lblFmt.Get(), appButtons[i], appEnabled[i] ? (isHov ? textMain.Get() : accent.Get()) : textSub.Get());
            if (appEnabled[i]) hitRegions_.push_back({ appButtons[i], appKinds[i], selected.id, 0 });
        }
        DrawTextStr(rt, iconName.empty() ? L"Icono extraído del acceso directo" : L"Icono personalizado: " + iconName,
            fileNameFmt.Get(), D2D1::RectF(left, y + 62.0f, right, y + 80.0f), textSub.Get());
        DrawTextStr(rt, L"AJUSTE DE IMAGEN", secFmt.Get(), D2D1::RectF(left, y + 82.0f, right, y + 100.0f), textSub.Get());
        const wchar_t* fitLabels[] = { L"Cubrir", L"Contener", L"Estirar" };
        const float fitGap = 10.0f;
        const float fitWidth = (contentW - fitGap * 3.0f) / 4.0f;
        for (int i = 0; i < 3; ++i) {
            const auto fit = static_cast<ImageFit>(i);
            const D2D1_RECT_F fitRect = D2D1::RectF(
                left + i * (fitWidth + fitGap), y + 102.0f,
                left + i * (fitWidth + fitGap) + fitWidth, y + 130.0f
            );
            const bool fitActive = selected.appIconFit == fit;
            const bool fitHovered = hoveredKind_ == HitKind::AppIconFitOption && hoveredValue_ == i;
            rt->FillRoundedRectangle(D2D1::RoundedRect(fitRect, 7.0f, 7.0f), fitActive ? textMain.Get() : fitHovered ? cardHov.Get() : cardBg.Get());
            DrawTextStr(rt, fitLabels[i], lblFmt.Get(), fitRect, fitActive ? stageBg.Get() : textSub.Get());
            hitRegions_.push_back({ fitRect, HitKind::AppIconFitOption, selected.id, i });
        }
        const D2D1_RECT_F insetRect = D2D1::RectF(
            left + 3.0f * (fitWidth + fitGap), y + 102.0f,
            left + 3.0f * (fitWidth + fitGap) + fitWidth, y + 130.0f
        );
        const bool insetHovered = hoveredKind_ == HitKind::ToggleAppIconInset;
        rt->FillRoundedRectangle(D2D1::RoundedRect(insetRect, 7.0f, 7.0f), insetHovered ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, selected.appIconInset ? L"Imagen reducida: Sí" : L"Imagen reducida: No",
            lblFmt.Get(), insetRect, selected.appIconInset ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ insetRect, HitKind::ToggleAppIconInset, selected.id, 0 });
        const D2D1_RECT_F backgroundRect = D2D1::RectF(left, y + 138.0f, left + 140.0f, y + 168.0f);
        const bool backgroundHovered = hoveredKind_ == HitKind::ToggleShowBackground;
        rt->FillRoundedRectangle(D2D1::RoundedRect(backgroundRect, 7.0f, 7.0f), backgroundHovered ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, selected.showBackground ? L"Fondo: Sí" : L"Fondo: No", lblFmt.Get(), backgroundRect, selected.showBackground ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ backgroundRect, HitKind::ToggleShowBackground, selected.id, 0 });
        const D2D1_RECT_F backgroundColorRect = D2D1::RectF(left + 150.0f, y + 138.0f, right, y + 168.0f);
        const bool colorHovered = hoveredKind_ == HitKind::PickAppBackground;
        rt->FillRoundedRectangle(D2D1::RoundedRect(backgroundColorRect, 7.0f, 7.0f), colorHovered ? cardHov.Get() : cardBg.Get());
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> appBackgroundColor;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.appBackgroundRgb, 1.0f), appBackgroundColor.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(backgroundColorRect.left + 15.0f, (backgroundColorRect.top + backgroundColorRect.bottom) * 0.5f), 7.0f, 7.0f), appBackgroundColor.Get());
        DrawTextStr(rt, L"Color del fondo...", lblFmt.Get(),
            D2D1::RectF(backgroundColorRect.left + 28.0f, backgroundColorRect.top, backgroundColorRect.right - 4.0f, backgroundColorRect.bottom),
            colorHovered ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ backgroundColorRect, HitKind::PickAppBackground, selected.id, 0 });
        y += 176.0f;
    } else if (isImage) {
        const float gap = 14.0f;
        const float changeW = (contentW - gap) * 0.68f;

        const std::wstring fileName = ImageWidget::FileNameFromPath(selected.imagePath);
        auto fileNameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 11.5f, DWRITE_TEXT_ALIGNMENT_TRAILING);
        DrawTextStr(rt, fileName.empty() ? L"Ninguna imagen seleccionada" : fileName.c_str(),
            fileNameFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());

        const float btnY = y + 22.0f;
        const D2D1_RECT_F changeRect = D2D1::RectF(left, btnY, left + changeW, btnY + 32.0f);
        const D2D1_RECT_F clearRect = D2D1::RectF(left + changeW + gap, btnY, right, btnY + 32.0f);
        const bool changeHov = (hoveredKind_ == HitKind::PickImage);
        const bool clearHov = (hoveredKind_ == HitKind::ClearImage);

        rt->FillRoundedRectangle(D2D1::RoundedRect(changeRect, 8.0f, 8.0f), changeHov ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, L"Cambiar imagen...", lblFmt.Get(), changeRect, changeHov ? textMain.Get() : accent.Get());
        hitRegions_.push_back({ changeRect, HitKind::PickImage, selected.id, 0 });

        rt->FillRoundedRectangle(D2D1::RoundedRect(clearRect, 8.0f, 8.0f), cardBg.Get());
        DrawTextStr(rt, L"Quitar", lblFmt.Get(), clearRect, selected.imagePath.empty() ? textSub.Get() : (clearHov ? textMain.Get() : textSub.Get()));
        if (!selected.imagePath.empty()) {
            hitRegions_.push_back({ clearRect, HitKind::ClearImage, selected.id, 0 });
        }

        const float fitY = y + 62.0f;
        constexpr float fitGap = 8.0f;
        const float fitW = (contentW - fitGap * 4.0f) / 5.0f;
        const wchar_t* labels[] = {
            L"Cubrir", L"Contener", L"Estirar",
            selected.showBorder ? L"Borde: Sí" : L"Borde: No",
            selected.showBackground ? L"Fondo: Sí" : L"Fondo: No"
        };
        for (int i = 0; i < 5; ++i) {
            const bool isFitOption = i < 3;
            const auto fit = static_cast<ImageFit>(i);
            const bool isActive = isFitOption
                ? (selected.imageFit == fit)
                : (i == 3 ? selected.showBorder : selected.showBackground);
            const HitKind hitKind = isFitOption
                ? HitKind::ImageFitOption
                : (i == 3 ? HitKind::ToggleShowBorder : HitKind::ToggleShowBackground);
            const bool isHov = isFitOption
                ? (hoveredKind_ == hitKind && hoveredValue_ == i)
                : (hoveredKind_ == hitKind);
            const D2D1_RECT_F r = D2D1::RectF(left + i * (fitW + fitGap), fitY, left + i * (fitW + fitGap) + fitW, fitY + 32.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isActive ? textMain.Get() : isHov ? cardHov.Get() : cardBg.Get());
            DrawTextStr(rt, labels[i], lblFmt.Get(), r, isActive ? stageBg.Get() : textSub.Get());
            hitRegions_.push_back({ r, hitKind, selected.id, isFitOption ? i : 0 });
        }
        y += 124.0f;

    } else if (hasAccent && selected.style == ClockStyle::Volume) {
        DrawTextStr(rt, L"Arrastra la barra o usa la rueda para ajustar el volumen.", backFmt.Get(), D2D1::RectF(left,y,right,y+24),textMain.Get());
        DrawTextStr(rt, L"Pulsa el altavoz para silenciar o arrástralo para mover el widget.", backFmt.Get(), D2D1::RectF(left,y+26,right,y+50),textSub.Get());
        y += 66;
    } else if (isCalendar) {
        DrawTextStr(rt, L"Usa las flechas del widget para cambiar el mes.", backFmt.Get(), D2D1::RectF(left, y, right, y + 24.0f), textSub.Get());
        y += 30.0f;

    }

    // Accent (solo relojes) + Opacity
    const float halfW=isImage?(contentW-24)*.5f:contentW;

    if (isSplitXL) {
        DrawTextStr(rt, L"PERSONALIZAR EL RELOJ", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
        const HitKind kinds[] = {
            HitKind::PickAccentColor,
            HitKind::PickClockFont,
            HitKind::PickClockBackground
        };
        const wchar_t* labels[] = { L"Texto/borde", L"Letra/tam.", L"Fondo" };
        const std::uint32_t colors[] = {
            selected.accentRgb,
            0,
            selected.clockBackgroundRgb
        };
        constexpr float buttonGap = 5.0f;
        const float buttonW = (halfW - buttonGap * 2.0f) / 3.0f;
        for (int i = 0; i < 3; ++i) {
            const float x = left + i * (buttonW + buttonGap);
            const D2D1_RECT_F r = D2D1::RectF(x, y + 25.0f, x + buttonW, y + 56.0f);
            const bool hovered = hoveredKind_ == kinds[i];
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 7.0f, 7.0f), hovered ? cardHov.Get() : cardBg.Get());
            if (i != 1) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> swatch;
                rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(colors[i], 1.0f), swatch.GetAddressOf());
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.left + 12.0f, (r.top + r.bottom) * 0.5f), 5.5f, 5.5f), swatch.Get());
            }
            DrawTextStr(rt, labels[i], valFmt.Get(),
                D2D1::RectF(r.left + (i == 1 ? 3.0f : 22.0f), r.top, r.right - 3.0f, r.bottom),
                textMain.Get());
            hitRegions_.push_back({ r, kinds[i], selected.id, 0 });
        }
    } else if (hasAccent) {
        DrawTextStr(rt, L"COLOR PRINCIPAL", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
        for (int i = 0; i < kAccentPaletteCount; ++i) {
            const float cx = left + 16.0f + i * 40.0f;
            const float cy = y + 40.0f;
            const bool isActive = ((selected.accentRgb & 0xFFFFFFu) == (kAccentPalette[i].rgb & 0xFFFFFFu));
            const bool isHov = (hoveredKind_ == HitKind::AccentSwatch && hoveredValue_ == i);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> swBrush;
            rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(kAccentPalette[i].rgb, 1.0f), swBrush.GetAddressOf());
            const float radius = isHov ? 13.f : 11.f;
            rt->FillEllipse(Ellipse({cx,cy},radius,radius),swBrush.Get());
            if (isActive) rt->FillEllipse(Ellipse({cx,cy},4.f,4.f),stageBg.Get());
            hitRegions_.push_back({ D2D1::RectF(cx - 16.0f, cy - 16.0f, cx + 16.0f, cy + 16.0f), HitKind::AccentSwatch, selected.id, i });
        }

        const D2D1_RECT_F customRect = D2D1::RectF(left + halfW - 104.0f, y + 25.0f, left + halfW, y + 55.0f);
        const bool customHovered = (hoveredKind_ == HitKind::PickAccentColor);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(customRect, 7.0f, 7.0f),
            customHovered ? cardHov.Get() : cardBg.Get()
        );
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> currentColorBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.accentRgb, 1.0f), currentColorBrush.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(customRect.left + 16.0f, (customRect.top + customRect.bottom) * 0.5f), 7.0f, 7.0f), currentColorBrush.Get());
        DrawTextStr(rt, L"Elegir...", valFmt.Get(), D2D1::RectF(customRect.left + 29.0f, customRect.top, customRect.right - 5.0f, customRect.bottom), textMain.Get());
        hitRegions_.push_back({ customRect, HitKind::PickAccentColor, selected.id, 0 });
    } else if (isCalendar) {
        DrawTextStr(rt, L"FONDO DEL CALENDARIO", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
        const D2D1_RECT_F toggleRect = D2D1::RectF(left, y + 25.0f, left + 112.0f, y + 56.0f);
        const bool toggleHovered = (hoveredKind_ == HitKind::ToggleShowBackground);
        rt->FillRoundedRectangle(D2D1::RoundedRect(toggleRect, 7.0f, 7.0f), toggleHovered ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, selected.showBackground ? L"Fondo: Sí" : L"Fondo: No", lblFmt.Get(), toggleRect, selected.showBackground ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ toggleRect, HitKind::ToggleShowBackground, selected.id, 0 });

        const D2D1_RECT_F colorRect = D2D1::RectF(left + 120.0f, y + 25.0f, left + halfW, y + 56.0f);
        const bool colorHovered = (hoveredKind_ == HitKind::PickCalendarBackground);
        rt->FillRoundedRectangle(D2D1::RoundedRect(colorRect, 7.0f, 7.0f), colorHovered ? cardHov.Get() : cardBg.Get());
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundColorBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.backgroundRgb, 1.0f), backgroundColorBrush.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(colorRect.left + 16.0f, (colorRect.top + colorRect.bottom) * 0.5f), 7.0f, 7.0f), backgroundColorBrush.Get());
        DrawTextStr(rt, L"Color...", valFmt.Get(), D2D1::RectF(colorRect.left + 29.0f, colorRect.top, colorRect.right - 5.0f, colorRect.bottom), textMain.Get());
        hitRegions_.push_back({ colorRect, HitKind::PickCalendarBackground, selected.id, 0 });

        DrawTextStr(rt, L"COLOR PRINCIPAL DE FUENTE", secFmt.Get(), D2D1::RectF(left, y + 63.0f, left + halfW, y + 81.0f), textSub.Get());
        const D2D1_RECT_F fontColorRect = D2D1::RectF(left, y + 86.0f, left + halfW, y + 117.0f);
        const bool fontColorHovered = (hoveredKind_ == HitKind::PickCalendarFont);
        rt->FillRoundedRectangle(D2D1::RoundedRect(fontColorRect, 7.0f, 7.0f), fontColorHovered ? cardHov.Get() : cardBg.Get());
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fontColorBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.calendarFontRgb, 1.0f), fontColorBrush.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fontColorRect.left + 16.0f, (fontColorRect.top + fontColorRect.bottom) * 0.5f), 7.0f, 7.0f), fontColorBrush.Get());
        DrawTextStr(rt, L"Elegir color de fuente...", valFmt.Get(), D2D1::RectF(fontColorRect.left + 29.0f, fontColorRect.top, fontColorRect.right - 5.0f, fontColorRect.bottom), textMain.Get());
        hitRegions_.push_back({ fontColorRect, HitKind::PickCalendarFont, selected.id, 0 });
    }

    if (hasAccent || isCalendar) y+=isCalendar?140.f:80.f;
    const float opLeft=isImage?left+halfW+24:left;
    const float opTrackLeft=left;
    DrawTextStr(rt, L"Opacidad", secFmt.Get(), D2D1::RectF(opTrackLeft, y, right - 48.0f, y + 18.0f), textSub.Get());
    wchar_t opText[16]{};
    std::swprintf(opText, 16, L"%d%%", static_cast<int>(selected.opacity * 100.0f + 0.5f));
    DrawTextStr(rt, opText, valFmt.Get(), D2D1::RectF(right - 50.0f, y, right, y + 18.0f), textMain.Get());

    opacityTrackRect_=RectF(left+8,y+37,right-8,y+41);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush, whiteThumb;
    rt->CreateSolidColorBrush(D2D1::ColorF(0x626262u), trackBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), whiteThumb.GetAddressOf());
    rt->FillRoundedRectangle(D2D1::RoundedRect(opacityTrackRect_, 5.0f, 5.0f), trackBrush.Get());


    const float opFrac = std::clamp((selected.opacity - 0.25f) / (0.96f - 0.25f), 0.0f, 1.0f);
    const float knobX = opacityTrackRect_.left + (opacityTrackRect_.right - opacityTrackRect_.left) * opFrac;
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(opacityTrackRect_.left + 1.0f, opacityTrackRect_.top + 1.0f, knobX, opacityTrackRect_.bottom - 1.0f), 4.0f, 4.0f), accent.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, (opacityTrackRect_.top + opacityTrackRect_.bottom) * 0.5f), 8.0f, 8.0f), accent.Get());
    hitRegions_.push_back({ D2D1::RectF(opacityTrackRect_.left - 6.0f, opacityTrackRect_.top - 12.0f, opacityTrackRect_.right + 6.0f, opacityTrackRect_.bottom + 12.0f), HitKind::OpacitySlider, selected.id, 0 });

    // Tamaño (sliders discretos) + Opciones
    y+=70;
    if (isImage) {
        wchar_t colsVal[48], rowsVal[48], colsBubble[8], rowsBubble[8];
        std::swprintf(colsVal, 48, L"%d columnas", selected.gridCols);
        std::swprintf(rowsVal, 48, L"%d filas", selected.gridRows);
        std::swprintf(colsBubble, 8, L"%d", selected.gridCols);
        std::swprintf(rowsBubble, 8, L"%d", selected.gridRows);
        DrawDiscreteSlider(
            rt, D2D1::RectF(left, y, left + halfW, y + 68.0f),
            kImageMinCells, kImageMaxCols, selected.gridCols,
            L"COLUMNAS (2–10)", colsVal, colsBubble,
            accent.Get(), textMain.Get(), textSub.Get(), secFmt.Get(), valFmt.Get(),
            HitKind::SizeColsSlider, selected.id
        );
        DrawDiscreteSlider(
            rt, D2D1::RectF(opLeft, y, right, y + 68.0f),
            kImageMinCells, kImageMaxCells, selected.gridRows,
            L"FILAS (2–4)", rowsVal, rowsBubble,
            accent.Get(), textMain.Get(), textSub.Get(), secFmt.Get(), valFmt.Get(),
            HitKind::SizeRowsSlider, selected.id
        );
    } else if (isApp) {
        DrawTextStr(rt, L"TAMAÑO FIJO", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
        DrawTextStr(rt, L"1 × 1 casilla", valFmt.Get(), D2D1::RectF(left, y + 24.0f, left + halfW, y + 52.0f), textMain.Get());
        y += 68.0f;
    } else {
        const auto szPresets = SizeOptions(selected);
        const int szCount = static_cast<int>(szPresets.size());
        int activeIdx = 0;
        for (int i = 0; i < szCount; ++i) {
            if (szPresets[i].cols == selected.gridCols && szPresets[i].rows == selected.gridRows) {
                activeIdx = i;
                break;
            }
        }
        wchar_t sizeLabel[32]{};
        std::swprintf(sizeLabel, 32, L"%d×%d", selected.gridCols, selected.gridRows);
        DrawDiscreteSlider(
            rt, D2D1::RectF(left, y, left + halfW, y + 68.0f),
            0, szCount - 1, activeIdx,
            L"Tamaño", sizeLabel, sizeLabel,
            accent.Get(), textMain.Get(), textSub.Get(), secFmt.Get(), valFmt.Get(),
            HitKind::SizeSlider, selected.id
        );
        y+=74;
        auto toggle=[&](int col,int row,HitKind kind,const wchar_t* name,bool on) {
            float x=left+col*contentW/3, top=y+row*70;
            auto area=RectF(x,top,x+contentW/3-8,top+60);
            bool hot=hoveredKind_==kind;
            DrawTextStr(rt,name,backFmt.Get(),RectF(x,top,area.right,top+20),hot?textMain.Get():textSub.Get());
            auto track=RoundedRect(RectF(x,top+28,x+46,top+50),11,11);
            rt->FillRoundedRectangle(track,on?accent.Get():trackBrush.Get());
            rt->FillEllipse(Ellipse({x+(on?35.f:11.f),top+39},hot?10.f:9.f,hot?10.f:9.f),on?stageBg.Get():whiteThumb.Get());
            hitRegions_.push_back({area,kind,selected.id,0});
        };
        toggle(0,0,HitKind::ToggleShowBorder,L"Borde",selected.showBorder);
        if (!isCalendar) toggle(1,0,HitKind::ToggleShowBackground,L"Fondo",selected.showBackground);
        if ((isMusic && selected.musicStyle!=MusicStyle::Solid) || (hasAccent && selected.style>=ClockStyle::Dial))
            toggle(2,0,HitKind::ToggleBlurBg,L"Desenfoque",selected.blurArtBackground);
        if (hasAccent && selected.style<=ClockStyle::Dial) {
            if (selected.style!=ClockStyle::Dial) {
                toggle(0,1,HitKind::Toggle24Hour,L"Formato 24 h",selected.use24Hour);
                toggle(2,1,HitKind::ToggleDate,L"Fecha",selected.showDate);
            }
            if (!isSplitXL) toggle(1,1,HitKind::ToggleSeconds,L"Segundos",selected.showSeconds);
        }
        if (isSplitXL) {
            const float x=left+2*contentW/3;
            const bool hot=hoveredKind_==HitKind::CycleClockBorderWidth;
            DrawTextStr(rt,L"Grosor del borde",backFmt.Get(),RectF(x,y,right,y+20),hot?textMain.Get():textSub.Get());
            const auto button=RectF(x,y+24,x+96,y+54);
            rt->FillRoundedRectangle(RoundedRect(button,9,9),hot?cardHov.Get():cardBg.Get());
            DrawTextStr(rt,std::to_wstring(selected.clockBorderWidth)+L" px",lblFmt.Get(),button,textMain.Get());
            hitRegions_.push_back({button,HitKind::CycleClockBorderWidth,selected.id,0});
        } else if (hasAccent && (selected.style==ClockStyle::Weather || selected.style==ClockStyle::Batteries)) {
            auto kind=selected.style==ClockStyle::Weather?HitKind::ChooseCity:HitKind::ChooseIndicators;
            std::wstring label=selected.style==ClockStyle::Weather?L"Ciudad · "+(selected.city.empty()?std::wstring(L"Automática"):selected.city):L"Elegir indicadores";
            auto r=RectF(left,y+72,right,y+112);
            rt->FillRoundedRectangle(RoundedRect(r,10,10),hoveredKind_==kind?cardHov.Get():cardBg.Get());
            DrawTextStr(rt,label,lblFmt.Get(),r,textMain.Get());
            hitRegions_.push_back({r,kind,selected.id,0});
        }
    }

    // Bottom actions
    const float btnY=h-74;
    rt->DrawLine({left,btnY-20},{right,btnY-20},border.Get());
    const float btnH = 36.0f;
    float sx = left;
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = D2D1::RectF(sx, btnY, sx + 98.0f, btnY + btnH);
        const bool isHov = (hoveredKind_ == HitKind::SnapPreset && hoveredValue_ == static_cast<int>(kSnapOptions[i].preset));
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, kSnapOptions[i].label, lblFmt.Get(), r, textSub.Get());
        hitRegions_.push_back({ r, HitKind::SnapPreset, selected.id, static_cast<int>(kSnapOptions[i].preset) });
        sx += 108.0f;
    }

    const auto rmRect=RectF(right-112,btnY,right,btnY+btnH);
    const bool rmHov = (hoveredKind_ == HitKind::RemoveSelected);
    rt->FillRoundedRectangle(D2D1::RoundedRect(rmRect, 8.0f, 8.0f), rmHov ? dangerText.Get() : dangerBg.Get());
    DrawTextStr(rt, L"Quitar widget", lblFmt.Get(), rmRect, rmHov ? stageBg.Get() : dangerText.Get());
    hitRegions_.push_back({ rmRect, HitKind::RemoveSelected, selected.id, 0 });
}

void WidgetManagerWindow::DrawSettingsPage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float /*h*/,
    std::size_t activeCount
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, cardHov, border, accent, warn, dangerBg, dangerText;
    rt->CreateSolidColorBrush(D2D1::ColorF(kText), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kMuted), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kSurface, .76f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kHover), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(kLine), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFFu), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFFD090u), warn.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.22f, 0.30f, 0.18f), dangerBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0xFF98A5u), dangerText.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 13.0f);
    auto valFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float padX = 30.0f;
    const float left = x0 + padX;
    const float right = x0 + w - padX;
    const float contentW = right - left;

    const ManagerDiagnostics diag = callbacks_.getDiagnostics ? callbacks_.getDiagnostics() : ManagerDiagnostics{};

    float y = kTopNavHeight + 22.0f;
    DrawTextStr(rt, L"Configuración", titleFmt.Get(), D2D1::RectF(left, y, right, y + 32.0f), textMain.Get());
    y += 46.0f;

    const auto integration = D2D1::RectF(left,y,right,y+64);
    bool enabled=shellnew::enabled();
    rt->FillRoundedRectangle(D2D1::RoundedRect(integration,14,14),
        hoveredKind_==HitKind::ToggleShellNew ? cardHov.Get() : cardBg.Get());
    DrawTextStr(rt,L"Mostrar «VoidShell widget» en el menú Nuevo del escritorio",lblFmt.Get(),
        D2D1::RectF(left+20,y,right-90,y+64),textMain.Get());
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(right-68,y+21,right-22,y+43),11,11),
        enabled?accent.Get():border.Get());
    rt->FillEllipse(D2D1::Ellipse({right-(enabled?33.f:57.f),y+32},9,9),enabled?cardBg.Get():textMain.Get());
    hitRegions_.push_back({integration,HitKind::ToggleShellNew,0,0});
    y+=86;
    // Desktop integration info card
    DrawTextStr(rt, L"ESCRITORIO Y CUADRÍCULA", secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 24.0f;

    const D2D1_RECT_F infoCard = D2D1::RectF(left, y, right, y + 184.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(infoCard, 12.0f, 12.0f), cardBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(infoCard, 12.0f, 12.0f), border.Get(), 1.0f);

    auto drawRow = [&](float ry, const wchar_t* key, const std::wstring& val, ID2D1Brush* valBrush) {
        DrawTextStr(rt, key, lblFmt.Get(), D2D1::RectF(left + 20.0f, ry, right - 260.0f, ry + 34.0f), textSub.Get());
        DrawTextStr(rt, val, valFmt.Get(), D2D1::RectF(right - 340.0f, ry, right - 20.0f, ry + 34.0f), valBrush);
    };

    wchar_t cellBuf[64]{};
    std::swprintf(cellBuf, 64, L"Original de este PC · %d × %d px", diag.cellWidth, diag.cellHeight);
    wchar_t iconBuf[32]{};
    std::swprintf(iconBuf, 32, L"%d", diag.iconCount);
    wchar_t activeBuf[32]{};
    std::swprintf(activeBuf, 32, L"%zu", activeCount);

    drawRow(y + 10.0f,  L"Ventana host de iconos", diag.hostClass.empty() ? L"No detectada" : (L"SHELLDLL_DefView (" + diag.hostClass + L")"), textMain.Get());
    DrawTextStr(rt, L"Espaciado de celda", lblFmt.Get(),
        D2D1::RectF(left + 20, y + 44, right - 380, y + 78), textSub.Get());
    const wchar_t* original = diag.cellWidth > 0 && diag.cellHeight > 0 ? cellBuf : L"Original de este PC";
    for (int i = 0; i < 2; ++i) {
        const auto rect = D2D1::RectF(right - (i ? 128.f : 372.f), y + 46,
            right - (i ? 20.f : 134.f), y + 76);
        const bool active = diag.fixedSpacing == (i == 1);
        const bool hot = hoveredKind_ == HitKind::CellSpacing && hoveredValue_ == i;
        rt->FillRoundedRectangle(D2D1::RoundedRect(rect, 8, 8),
            active ? textMain.Get() : hot ? cardHov.Get() : border.Get());
        DrawTextStr(rt, i ? L"76 × 98 px" : original, btnFmt.Get(), rect,
            active ? cardBg.Get() : textMain.Get());
        hitRegions_.push_back({rect, HitKind::CellSpacing, 0, i});
    }
    drawRow(y + 78.0f,  L"Iconos detectados en escritorio", iconBuf, textMain.Get());
    drawRow(y + 112.0f, L"Widgets activos", activeBuf, accent.Get());
    drawRow(y + 144.0f, L"Organizar iconos automáticamente", diag.autoArrangeEnabled ? L"Activo (bloquea reubicación)" : L"Desactivado", diag.autoArrangeEnabled ? warn.Get() : textMain.Get());

    y += 198.0f;

    // Actions card
    DrawTextStr(rt, L"ACCIONES", secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 24.0f;

    const float gap = 12.0f;
    const float bw = (contentW - gap) * 0.5f;
    const float bh = 38.0f;

    // Wide full-width button for Wallpaper Folder selection right under ACCIONES
    {
        if (!wallpaperFolderLoaded_) {
            LoadWallpaperFolder();
        }
        const D2D1_RECT_F wpRect = D2D1::RectF(left, y, right, y + bh);
        const bool isHov = (hoveredKind_ == HitKind::WallpaperPickFolder);
        rt->FillRoundedRectangle(D2D1::RoundedRect(wpRect, 9.0f, 9.0f), isHov ? cardHov.Get() : cardBg.Get());
        DrawTextStr(rt, L"Carpeta de wallpapers", lblFmt.Get(), D2D1::RectF(wpRect.left + 18.0f, wpRect.top, wpRect.left + 210.0f, wpRect.bottom), textMain.Get());
        const std::wstring folderText = wallpaperFolder_.empty()
            ? L"Ninguna seleccionada · Elegir carpeta..."
            : wallpaperFolder_;
        DrawTextStr(rt, folderText, valFmt.Get(), D2D1::RectF(wpRect.left + 216.0f, wpRect.top, wpRect.right - 18.0f, wpRect.bottom), textSub.Get());
        hitRegions_.push_back({ wpRect, HitKind::WallpaperPickFolder, 0, 0 });
        y += bh + 12.0f;
    }

    auto drawBtn = [&](float bx, float by, float width, const wchar_t* label, HitKind kind, bool dangerStyle) {
        const D2D1_RECT_F r = D2D1::RectF(bx, by, bx + width, by + bh);
        const bool isHov = (hoveredKind_ == kind);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), dangerStyle ? (isHov ? dangerText.Get() : dangerBg.Get()) : (isHov ? cardHov.Get() : cardBg.Get()));
        DrawTextStr(rt, label, btnFmt.Get(), r, dangerStyle ? (isHov ? cardBg.Get() : dangerText.Get()) : textMain.Get());
        hitRegions_.push_back({ r, kind, 0, 0 });
    };

    drawBtn(left, y, bw, L"Reubicar iconos colisionando", HitKind::ResolveCollisions, false);
    drawBtn(left + bw + gap, y, bw, L"Abrir carpeta de configuración", HitKind::OpenConfigFolder, false);
    y += bh + 12.0f;
    drawBtn(left, y, bw, L"Quitar todos los widgets", HitKind::RemoveAllWidgets, true);
    drawBtn(left + bw + gap, y, bw, L"Salir de VoidShell", HitKind::ExitApp, true);

    y += bh + 16.0f;
    DrawTextStr(rt, L"CONFIGURACIÓN", secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 22.0f;
    DrawTextStr(rt, diag.configPath, lblFmt.Get(), D2D1::RectF(left, y, right, y + 26.0f), textSub.Get());
}

LRESULT CALLBACK WidgetManagerWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WidgetManagerWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<WidgetManagerWindow*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<WidgetManagerWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self != nullptr) {
        return self->WndProc(msg, wParam, lParam);
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT WidgetManagerWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ACTIVATEAPP:
        if (quick_ && !wParam && !pickingFile_ && IsWindowEnabled(hwnd_) && IsVisible()) Hide();
        break;
    case WM_GETMINMAXINFO: {
        auto info=reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize={760,540};
        return 0;
    }
    case WM_DPICHANGED: {
        auto r=reinterpret_cast<RECT*>(lParam);
        SetWindowPos(hwnd_,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        if (wParam!=SIZE_MINIMIZED && rt_) {
            rt_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            InvalidateRect(hwnd_,nullptr,FALSE);
        }
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        ::BeginPaint(hwnd_, &ps);
        Render();
        ::EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_TIMER:
        if (wParam == kPickerAnimationTimer && quick_ && IsVisible()) {
            Render();
        } else if (wParam == kPreviewTimerId && IsVisible() &&
            (page_ == Page::Home || page_ == Page::ActiveWidgets || page_ == Page::EditWidget)) {
            Render();
        } else if (wParam == kSlideTimerId) {
            if (std::abs(wallpaperSlideOffset_) <= 0.03f) {
                wallpaperSlideOffset_ = 0.0f;
                ::KillTimer(hwnd_, kSlideTimerId);
            } else {
                wallpaperSlideOffset_ *= 0.72f;
            }
            if (IsVisible() && page_ == Page::Home) {
                Render();
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (wallpaperPicker_) {
            switch (wParam) {
            case VK_ESCAPE: Hide(); break;
            case VK_UP: FocusWallpaper(wallpaperIndex_ - 1); break;
            case VK_DOWN: FocusWallpaper(wallpaperIndex_ + 1); break;
            case VK_PRIOR: FocusWallpaper(wallpaperIndex_ - wallpaperRows_); break;
            case VK_NEXT: FocusWallpaper(wallpaperIndex_ + wallpaperRows_); break;
            case VK_HOME: FocusWallpaper(0); break;
            case VK_END: FocusWallpaper(int(wallpapers_.size()) - 1); break;
            case VK_RETURN: ConfirmWallpaper(); break;
            }
            return 0;
        }
        if (quick_ && page_==Page::EditWidget) {
            if (wParam==VK_ESCAPE || wParam==VK_RETURN) Hide();
            return 0;
        }
        if (quick_) {
            switch(wParam) {
            case VK_ESCAPE: Hide(); break;
            case VK_UP: FocusRow(focusRow_-1); break;
            case VK_DOWN: FocusRow(focusRow_+1); break;
            case VK_LEFT: CycleVariant(-1); break;
            case VK_RIGHT: CycleVariant(1); break;
            case VK_RETURN: if (!(lParam & (1L<<30))) PickWidget(); break;
            }
            return 0;
        }
        if (wParam==VK_ESCAPE && page_==Page::EditWidget) { SetPage(Page::ActiveWidgets); Render(); return 0; }
        if (page_ == Page::Home) {
            if (wParam == VK_LEFT) {
                NavigateWallpaper(-1);
                return 0;
            }
            if (wParam == VK_RIGHT) {
                NavigateWallpaper(1);
                return 0;
            }
        }
        break;

    case WM_MOUSEHWHEEL:
        if (page_ == Page::Home && PtInRectF(bannerRect_, lastMouseDip_)) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0) {
                NavigateWallpaper(delta > 0 ? 1 : -1);
                return 0;
            }
        }
        break;

    case WM_MOUSEWHEEL: {
        if (wallpaperPicker_) {
            FocusWallpaper(wallpaperIndex_ + (GET_WHEEL_DELTA_WPARAM(wParam)>0 ? -1 : 1));
            return 0;
        }
        if (quick_ && page_==Page::Home) {
            FocusRow(focusRow_+(GET_WHEEL_DELTA_WPARAM(wParam)>0?-1:1));
            return 0;
        }
        if (maxScrollY_ > 0.0f) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            scrollY_ = std::clamp(scrollY_ - static_cast<float>(delta) * 0.45f, 0.0f, maxScrollY_);
            Render();
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!trackingMouseLeave_) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            if (::TrackMouseEvent(&tme)) {
                trackingMouseLeave_ = true;
            }
        }
        const D2D1_POINT_2F pt = PixelsToDips(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        lastMouseDip_ = pt;
        if (wallpaperPicker_) {
            const auto* item = HitTest(pt);
            if (item && item->kind == HitKind::WallpaperSelectIndex) FocusWallpaper(item->value);
        } else if (quick_ && page_==Page::Home) {
            const auto* item=HitTest(pt);
            if (item && item->kind==HitKind::PickerRow && focusRow_!=item->value) FocusRow(item->value);
        }
        if (draggingOpacity_) {
            ApplyOpacityAt(pt.x);
        } else if (draggingSlider_ != HitKind::None) {
            ApplyDiscreteSliderAt(draggingSlider_, pt.x);
        } else {
            UpdateHover(pt);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        trackingMouseLeave_ = false;
        if (hoveredKind_ != HitKind::None) {
            hoveredKind_ = HitKind::None;
            hoveredId_ = 0;
            hoveredValue_ = 0;
            Render();
        }
        return 0;

    case WM_LBUTTONDOWN: {
        const D2D1_POINT_2F pt = PixelsToDips(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        const HitRegion* hit = HitTest(pt);
        if (wallpaperPicker_) {
            if (!hit) {
                if (!PtInRectF(pickerBounds_, pt)) Hide();
            } else if (hit->kind == HitKind::PickerClose) Hide();
            else if (hit->kind == HitKind::WallpaperSelectIndex) FocusWallpaper(hit->value);
            else if (hit->kind == HitKind::WallpaperApply) ConfirmWallpaper();
            else if (hit->kind == HitKind::WallpaperPickFolder) {
                pickingFile_ = true;
                PickWallpaperFolder();
                pickingFile_ = false;
            }
            return 0;
        }
        if (quick_ && page_==Page::EditWidget && !hit && !PtInRectF(pickerBounds_,pt)) {
            Hide();
            return 0;
        }
        if (quick_ && page_==Page::Home) {
            if (hit && hit->kind == HitKind::PickerRow) {
                focusRow_=hit->value;
                PickWidget();
            } else if (hit && hit->kind == HitKind::PickerStyle) CycleVariant(hit->value);
            else if ((hit && hit->kind == HitKind::PickerClose) || !PtInRectF(pickerBounds_,pt)) Hide();
            return 0;
        }
        if (hit != nullptr && hit->kind == HitKind::OpacitySlider) {
            draggingOpacity_ = true;
            ::SetCapture(hwnd_);
            ApplyOpacityAt(pt.x);
        } else if (hit != nullptr && (hit->kind == HitKind::SizeSlider ||
                                       hit->kind == HitKind::SizeColsSlider ||
                                       hit->kind == HitKind::SizeRowsSlider)) {
            draggingSlider_ = hit->kind;
            ::SetCapture(hwnd_);
            ApplyDiscreteSliderAt(hit->kind, pt.x);
        } else {
            HandleClick(pt);
        }
        return 0;
    }

    case WM_LBUTTONUP:
        if (draggingOpacity_ || draggingSlider_ != HitKind::None) {
            draggingOpacity_ = false;
            draggingSlider_ = HitKind::None;
            if (::GetCapture() == hwnd_) {
                ::ReleaseCapture();
            }
        }
        return 0;

    case WM_CAPTURECHANGED:
        draggingOpacity_ = false;
        draggingSlider_ = HitKind::None;
        return 0;

    case WM_CLOSE:
        Hide();
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace voidshell
