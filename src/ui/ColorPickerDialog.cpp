#include "ui/ColorPickerDialog.hpp"

#include <commdlg.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace voidshell {

namespace {

constexpr wchar_t kWindowClass[] = L"VoidShellColorPickerDialog";
constexpr int kEditId = 1001;
constexpr int kPickerId = 1002;
constexpr int kPreviewId = 1003;
constexpr int kOkId = 1004;
constexpr int kCancelId = 1005;

struct DialogState {
    std::uint32_t initialRgb = 0;
    std::uint32_t resultRgb = 0;
    bool done = false;
    bool accepted = false;
    HWND edit = nullptr;
    HWND preview = nullptr;
};

COLORREF ToColorRef(std::uint32_t rgb) noexcept {
    return RGB((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu);
}

bool ParseHexColor(const wchar_t* text, std::uint32_t& rgb) noexcept {
    while (*text && std::iswspace(*text)) {
        ++text;
    }
    if (*text == L'#') {
        ++text;
    }
    if (std::wcslen(text) != 6) {
        return false;
    }

    std::uint32_t value = 0;
    for (int i = 0; i < 6; ++i) {
        const wchar_t ch = text[i];
        const int digit = ch >= L'0' && ch <= L'9' ? ch - L'0'
            : (ch >= L'a' && ch <= L'f' ? ch - L'a' + 10
               : (ch >= L'A' && ch <= L'F' ? ch - L'A' + 10 : -1));
        if (digit < 0) {
            return false;
        }
        value = (value << 4) | static_cast<std::uint32_t>(digit);
    }
    rgb = value;
    return true;
}

void SetEditColor(HWND edit, std::uint32_t rgb) {
    wchar_t text[8]{};
    std::swprintf(text, 8, L"#%06X", rgb & 0xFFFFFFu);
    ::SetWindowTextW(edit, text);
}

LRESULT CALLBACK ColorDialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<DialogState*>(create->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) {
        return ::DefWindowProcW(hwnd, message, wParam, lParam);
    }

    switch (message) {
    case WM_CREATE:
        state->edit = ::CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            16, 44, 178, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditId)), nullptr, nullptr);
        ::SendMessageW(state->edit, EM_SETLIMITTEXT, 7, 0);
        SetEditColor(state->edit, state->initialRgb);
        ::CreateWindowExW(0, L"BUTTON", L"Elegir color...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            208, 44, 150, 26, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerId)), nullptr, nullptr);
        state->preview = ::CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            16, 82, 342, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPreviewId)), nullptr, nullptr);
        ::CreateWindowExW(0, L"BUTTON", L"Aceptar", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            198, 126, 76, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kOkId)), nullptr, nullptr);
        ::CreateWindowExW(0, L"BUTTON", L"Cancelar", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            282, 126, 76, 28, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCancelId)), nullptr, nullptr);
        ::CreateWindowExW(0, L"STATIC", L"Código de color ( #RRGGBB ):", WS_CHILD | WS_VISIBLE,
            16, 20, 342, 20, hwnd, nullptr, nullptr, nullptr);
        ::SetFocus(state->edit);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wParam) == kEditId && HIWORD(wParam) == EN_CHANGE) {
            ::InvalidateRect(state->preview, nullptr, TRUE);
            return 0;
        }
        if (LOWORD(wParam) == kPickerId) {
            wchar_t text[16]{};
            ::GetWindowTextW(state->edit, text, static_cast<int>(std::size(text)));
            std::uint32_t current = state->resultRgb;
            ParseHexColor(text, current);
            static COLORREF customColors[16]{};
            CHOOSECOLORW picker{};
            picker.lStructSize = sizeof(picker);
            picker.hwndOwner = hwnd;
            picker.rgbResult = ToColorRef(current);
            picker.lpCustColors = customColors;
            picker.Flags = CC_FULLOPEN | CC_RGBINIT;
            if (::ChooseColorW(&picker)) {
                state->resultRgb = (static_cast<std::uint32_t>(GetRValue(picker.rgbResult)) << 16)
                    | (static_cast<std::uint32_t>(GetGValue(picker.rgbResult)) << 8)
                    | static_cast<std::uint32_t>(GetBValue(picker.rgbResult));
                SetEditColor(state->edit, state->resultRgb);
            }
            return 0;
        }
        if (LOWORD(wParam) == kOkId || LOWORD(wParam) == IDOK) {
            wchar_t text[16]{};
            ::GetWindowTextW(state->edit, text, static_cast<int>(std::size(text)));
            if (!ParseHexColor(text, state->resultRgb)) {
                ::MessageBoxW(hwnd, L"Escribe un color hexadecimal válido, por ejemplo #202020.", L"Color no válido", MB_OK | MB_ICONWARNING);
                ::SetFocus(state->edit);
                return 0;
            }
            state->accepted = true;
            state->done = true;
            ::DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(wParam) == kCancelId || LOWORD(wParam) == IDCANCEL) {
            state->done = true;
            ::DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_DRAWITEM:
        if (wParam == kPreviewId) {
            const auto* draw = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            wchar_t text[16]{};
            ::GetWindowTextW(state->edit, text, static_cast<int>(std::size(text)));
            std::uint32_t rgb = state->resultRgb;
            ParseHexColor(text, rgb);
            const HBRUSH brush = ::CreateSolidBrush(ToColorRef(rgb));
            ::FillRect(draw->hDC, &draw->rcItem, brush);
            ::DeleteObject(brush);
            ::DrawEdge(draw->hDC, const_cast<RECT*>(&draw->rcItem), EDGE_SUNKEN, BF_RECT);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        state->done = true;
        ::DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        state->done = true;
        return 0;
    }
    return ::DefWindowProcW(hwnd, message, wParam, lParam);
}

bool EnsureColorDialogClass() {
    static ATOM windowClass = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = ColorDialogProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kWindowClass;
        return ::RegisterClassExW(&wc);
    }();
    return windowClass != 0 || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

} // namespace

bool ShowColorPickerDialog(HWND owner, std::uint32_t& rgb) {
    if (!EnsureColorDialogClass()) {
        ::MessageBoxW(owner, L"No se pudo abrir el selector de color.", L"VoidShell", MB_OK | MB_ICONERROR);
        return false;
    }

    DialogState state{};
    state.initialRgb = rgb & 0xFFFFFFu;
    state.resultRgb = state.initialRgb;

    RECT ownerRect{};
    if (owner && ::GetWindowRect(owner, &ownerRect)) {
        const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - 382) / 2;
        const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - 190) / 2;
        HWND dialog = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT,
            kWindowClass, L"Seleccionar color",
            WS_POPUP | WS_CAPTION | WS_SYSMENU,
            x, y, 382, 190, owner, nullptr, ::GetModuleHandleW(nullptr), &state);
        if (!dialog) {
            ::MessageBoxW(owner, L"No se pudo crear el selector de color.", L"VoidShell", MB_OK | MB_ICONERROR);
            return false;
        }

        ::EnableWindow(owner, FALSE);
        ::ShowWindow(dialog, SW_SHOW);
        ::UpdateWindow(dialog);
        MSG msg{};
        while (!state.done) {
            const BOOL status = ::GetMessageW(&msg, nullptr, 0, 0);
            if (status <= 0) {
                if (status == 0) {
                    ::PostQuitMessage(static_cast<int>(msg.wParam));
                }
                state.done = true;
                break;
            }
            if (!::IsDialogMessageW(dialog, &msg)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }
        if (::IsWindow(dialog)) {
            ::DestroyWindow(dialog);
        }
        ::EnableWindow(owner, TRUE);
        ::SetActiveWindow(owner);
    } else {
        ::MessageBoxW(owner, L"No se pudo determinar la posición del selector de color.", L"VoidShell", MB_OK | MB_ICONERROR);
        return false;
    }

    if (state.accepted) {
        rgb = state.resultRgb;
    }
    return state.accepted;
}

} // namespace voidshell
