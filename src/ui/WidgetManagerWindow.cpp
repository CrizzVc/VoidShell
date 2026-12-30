#include "ui/WidgetManagerWindow.hpp"

#include <commdlg.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <windowsx.h>

#include "ui/ColorPickerDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <string>

namespace voidshell {

namespace {

constexpr float kLogicalWidth = 980.0f;
constexpr float kLogicalHeight = 650.0f;
constexpr float kSidebarWidth = 220.0f;
constexpr float kPi = 3.14159265358979323846f;
constexpr DWORD kDwmUseImmersiveDarkMode = 20;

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
        rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush);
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

struct SnapOption {
    ClockSnapPreset preset;
    const wchar_t* label;
};

constexpr SnapOption kSnapOptions[] = {
    { ClockSnapPreset::TopRight,    L"Sup. der." },
    { ClockSnapPreset::TopLeft,     L"Sup. izq." },
    { ClockSnapPreset::BottomRight, L"Inf. der." }
};

constexpr const wchar_t* kStyleDescriptions[] = {
    L"Reloj digital limpio con barra de segundos",
    L"Esfera minimalista con manecillas suaves",
    L"Tipografía vertical en contraste",
    L"Anillo circular de segundos luminoso",
    L"Hora grande sin segundos; fuente y tarjeta personalizables"
};

struct DesktopNamePrompt {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    bool done = false;
    bool accepted = false;
    std::wstring name;
};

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
    if (msg == WM_CREATE) {
        ::CreateWindowExW(0, L"STATIC", L"Nombre del diseño:", WS_CHILD | WS_VISIBLE,
            18, 16, 300, 22, hwnd, nullptr, nullptr, nullptr);
        prompt->edit = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Mi escritorio",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 18, 42, 300, 26,
            hwnd, reinterpret_cast<HMENU>(100), nullptr, nullptr);
        ::CreateWindowExW(0, L"BUTTON", L"Guardar", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            144, 82, 82, 28, hwnd, reinterpret_cast<HMENU>(IDOK), nullptr, nullptr);
        ::CreateWindowExW(0, L"BUTTON", L"Cancelar", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            236, 82, 82, 28, hwnd, reinterpret_cast<HMENU>(IDCANCEL), nullptr, nullptr);
        ::SendMessageW(prompt->edit, EM_SETSEL, 0, -1);
        ::SetFocus(prompt->edit);
        return 0;
    }
    if (msg == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)) {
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
                ::MessageBoxW(hwnd, L"Escribe un nombre para el diseño.", L"VoidShell", MB_ICONINFORMATION | MB_OK);
                return 0;
            }
            prompt->accepted = true;
        }
        prompt->done = true;
        ::DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_CLOSE) {
        prompt->done = true;
        ::DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_DESTROY) {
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
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = className;
        registered = ::RegisterClassExW(&wc) != 0 || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    if (!registered) {
        return false;
    }

    DesktopNamePrompt prompt{};
    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    RECT rect{ 0, 0, 340, 150 };
    ::AdjustWindowRectEx(&rect, style, FALSE, WS_EX_DLGMODALFRAME);
    HWND hwnd = ::CreateWindowExW(WS_EX_DLGMODALFRAME, className, L"Guardar diseño",
        style, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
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

bool WidgetManagerWindow::Create(HINSTANCE hInstance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &WidgetManagerWindow::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"VoidShell_ManagerWindow";

    if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const UINT dpi = ::GetDpiForSystem();
    const float scale = static_cast<float>(dpi) / 96.0f;

    RECT wr{ 0, 0, static_cast<LONG>(kLogicalWidth * scale), static_cast<LONG>(kLogicalHeight * scale) };
    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    ::AdjustWindowRectExForDpi(&wr, kStyle, FALSE, 0, dpi);

    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    const int screenW = ::GetSystemMetrics(SM_CXSCREEN);
    const int screenH = ::GetSystemMetrics(SM_CYSCREEN);
    const int posX = std::max(0, (screenW - winW) / 2);
    const int posY = std::max(0, (screenH - winH) / 2);

    hwnd_ = ::CreateWindowExW(
        0,
        wc.lpszClassName,
        L"VoidShell",
        kStyle,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance, this
    );

    if (hwnd_ == nullptr) {
        return false;
    }

    const BOOL darkMode = TRUE;
    ::DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &darkMode, sizeof(darkMode));
    return true;
}

void WidgetManagerWindow::Destroy() noexcept {
    ReleaseRenderTarget();
    if (hwnd_ != nullptr) {
        ::KillTimer(hwnd_, kPreviewTimerId);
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
            if (page_ == Page::Home || page_ == Page::EditWidget) {
                ::SetTimer(hwnd_, kPreviewTimerId, 1000, nullptr);
            } else {
                ::KillTimer(hwnd_, kPreviewTimerId);
            }
        }
    }
}

void WidgetManagerWindow::Show(std::uint32_t selectWidgetId) {
    if (hwnd_ == nullptr) {
        return;
    }
    if (selectWidgetId != 0) {
        selectedId_ = selectWidgetId;
        SetPage(Page::EditWidget);
    } else if (page_ == Page::EditWidget && selectedId_ == 0) {
        SetPage(Page::Home);
    }
    Refresh(selectedId_);
    ::ShowWindow(hwnd_, SW_SHOW);
    ::SetForegroundWindow(hwnd_);
    if (page_ == Page::Home || page_ == Page::EditWidget) {
        ::SetTimer(hwnd_, kPreviewTimerId, 1000, nullptr);
    } else {
        ::KillTimer(hwnd_, kPreviewTimerId);
    }
}

void WidgetManagerWindow::Hide() const noexcept {
    if (hwnd_ != nullptr) {
        ::KillTimer(hwnd_, kPreviewTimerId);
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
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE),
            0.0f, 0.0f
        ),
        D2D1::HwndRenderTargetProperties(hwnd_, size),
        rt_.ReleaseAndGetAddressOf()
    );
    return SUCCEEDED(hr);
}

void WidgetManagerWindow::ReleaseRenderTarget() noexcept {
    previewArtBitmap_.Reset();
    previewBlurredBitmap_.Reset();
    previewArtVersion_ = 0;
    previewImageCache_.clear();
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
    if (previewImageCache_.size() >= 24) {
        previewImageCache_.clear();
    }
    PreviewImageEntry entry;
    entry.stamp = stamp;
    entry.bitmap = ImageWidget::LoadBitmapFromFile(rt, path);
    const auto [inserted, _] = previewImageCache_.insert_or_assign(path, std::move(entry));
    return inserted->second.bitmap.Get();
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
                const bool isMusic = (cfg.kind == WidgetKind::Music);
                const bool isCalendar = (cfg.kind == WidgetKind::Calendar);
                const bool isSplitXL = cfg.kind == WidgetKind::Clock && cfg.style == ClockStyle::SplitXL;
                const int presetCount = isCalendar ? 3 : ((isMusic || isSplitXL) ? 5 : 4);
                if (step < 0 || step >= presetCount) {
                    return;
                }
                const SizePreset* presets = isCalendar
                    ? kCalendarSizePresets
                    : (isMusic ? kMusicSizePresets : (isSplitXL ? kClockXlSizePresets : kClockSizePresets));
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
    const std::wstring& bubbleLabel,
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

    const float x0 = area.left + 12.0f;
    const float x1 = area.right - 12.0f;
    const float cy = area.top + 54.0f;
    const float thumbX = x0 + (x1 - x0) * frac;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> inactiveBrush, bubbleTextBrush;
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), inactiveBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.055f, 0.065f, 0.085f, 1.0f), bubbleTextBrush.GetAddressOf());

    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, cy - 2.0f, x1, cy + 2.0f), 2.0f, 2.0f), inactiveBrush.Get());
    if (thumbX > x0 + 0.5f) {
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(x0, cy - 2.0f, thumbX, cy + 2.0f), 2.0f, 2.0f),
            accentBrush
        );
    }

    // Marcas discretas de cada posición
    for (int i = 0; i < steps; ++i) {
        const float tx = x0 + (x1 - x0) * ((steps > 1) ? static_cast<float>(i) / static_cast<float>(steps - 1) : 0.0f);
        rt->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(tx, cy), i <= current ? 2.6f : 2.0f, i <= current ? 2.6f : 2.0f),
            i <= current ? accentBrush : inactiveBrush.Get()
        );
    }

    // Etiqueta flotante con el valor actual
    auto bubbleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, 10.5f, DWRITE_TEXT_ALIGNMENT_CENTER);
    const float bubbleW = std::max(34.0f, static_cast<float>(bubbleLabel.size()) * 7.5f + 14.0f);
    const float bubbleL = std::clamp(thumbX - bubbleW * 0.5f, area.left, area.right - bubbleW);
    const D2D1_RECT_F bubble = D2D1::RectF(bubbleL, cy - 34.0f, bubbleL + bubbleW, cy - 14.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(bubble, 6.0f, 6.0f), accentBrush);
    DrawTextStr(rt, bubbleLabel, bubbleFmt.Get(), bubble, bubbleTextBrush.Get());

    // Pulgar
    const float thumbR = isHov ? 9.5f : 8.5f;
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy), thumbR, thumbR), accentBrush);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy), thumbR, thumbR), inactiveBrush.Get(), 1.0f);

    const D2D1_RECT_F hitRect = D2D1::RectF(area.left, area.top + 20.0f, area.right, area.top + 68.0f);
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
    case HitKind::AddWithStyle:
        if (callbacks_.onAddWidget) {
            const std::uint32_t newId = callbacks_.onAddWidget(WidgetKind::Clock, static_cast<ClockStyle>(hit->value), MusicStyle::ClassicDark);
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
            SetPage(Page::ActiveWidgets);
            callbacks_.onRemoveWidget(targetId);
        }
        break;
    case HitKind::StyleOption: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.style = static_cast<ClockStyle>(hit->value);
            if (cfg.style == ClockStyle::SplitXL) {
                cfg.showSeconds = false;
            }
            callbacks_.onUpdateWidget(cfg, false);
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
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::ToggleBlurBg: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.blurArtBackground = !cfg.blurArtBackground;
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

    hitRegions_.clear();

    const D2D1_SIZE_F size = rt_->GetSize();
    const float w = size.width;
    const float h = size.height;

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

    const bool livePreview = page_ == Page::Home || page_ == Page::EditWidget;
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
    rt_->Clear(D2D1::ColorF(0.055f, 0.067f, 0.090f, 1.0f)); // #0E1117

    // Main page content first (clipped to content region)
    rt_->PushAxisAlignedClip(D2D1::RectF(kSidebarWidth, 0.0f, w, h), D2D1_ANTIALIAS_MODE_ALIASED);
    const float contentW = w - kSidebarWidth;
    switch (page_) {
    case Page::Home:
        DrawHomePage(rt_.Get(), kSidebarWidth, contentW, h, time, media);
        break;
    case Page::ActiveWidgets:
        DrawActiveWidgetsPage(rt_.Get(), kSidebarWidth, contentW, h, widgets, time);
        break;
    case Page::Desktops:
        DrawDesktopsPage(rt_.Get(), kSidebarWidth, contentW, h);
        break;
    case Page::EditWidget:
        if (selected != nullptr) {
            DrawEditWidgetPage(rt_.Get(), kSidebarWidth, contentW, h, *selected, time, media);
        }
        break;
    case Page::Settings:
        DrawSettingsPage(rt_.Get(), kSidebarWidth, contentW, h, widgets.size());
        break;
    }
    rt_->PopAxisAlignedClip();

    // Sidebar on top so clicks/labels never overlap
    DrawSidebar(rt_.Get(), kSidebarWidth, h, widgets.size());

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> divBrush;
    rt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f), divBrush.GetAddressOf());
    rt_->DrawLine(D2D1::Point2F(kSidebarWidth, 0.0f), D2D1::Point2F(kSidebarWidth, h), divBrush.Get(), 1.0f);

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseRenderTarget();
    }
}

void WidgetManagerWindow::DrawSidebar(ID2D1HwndRenderTarget* rt, float w, float h, std::size_t activeCount) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sideBg, activeBg, hoverBg, accent, textMain, textSub, badgeBg;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.075f, 0.094f, 0.137f, 1.0f), sideBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.16f), activeBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.05f), hoverBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.24f), badgeBg.GetAddressOf());

    rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, h), sideBg.Get());

    auto brandFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0f);
    auto navFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 13.5f);
    auto badgeFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto footFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 10.5f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    DrawTextStr(rt, L"VoidShell", brandFmt.Get(), D2D1::RectF(22.0f, 20.0f, w - 18.0f, 48.0f), textMain.Get());

    auto drawNavItem = [&](float y, const wchar_t* label, HitKind kind, bool isActive, int iconType, int badgeCount) {
        const D2D1_RECT_F r = D2D1::RectF(12.0f, y, w - 12.0f, y + 40.0f);
        const bool isHov = (hoveredKind_ == kind);
        if (isActive) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), activeBg.Get());
        } else if (isHov) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), hoverBg.Get());
        }

        ID2D1Brush* fg = isActive ? accent.Get() : (isHov ? textMain.Get() : textSub.Get());
        const float iconX = r.left + 20.0f;
        const float iconY = (r.top + r.bottom) * 0.5f;
        if (iconType == 0) {
            DrawHomeIcon(rt, iconX, iconY, fg);
        } else if (iconType == 1) {
            DrawGridIcon(rt, iconX, iconY, fg);
        } else {
            DrawSettingsIcon(rt, iconX, iconY, fg);
        }

        DrawTextStr(rt, label, navFmt.Get(), D2D1::RectF(r.left + 40.0f, r.top, r.right - 34.0f, r.bottom), fg);

        if (badgeCount >= 0) {
            wchar_t cnt[16]{};
            std::swprintf(cnt, 16, L"%d", badgeCount);
            const D2D1_RECT_F bRect = D2D1::RectF(r.right - 32.0f, iconY - 9.5f, r.right - 8.0f, iconY + 9.5f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(bRect, 9.5f, 9.5f), badgeBg.Get());
            DrawTextStr(rt, cnt, badgeFmt.Get(), bRect, accent.Get());
        }

        hitRegions_.push_back({ r, kind, 0, 0 });
    };

    drawNavItem(68.0f, L"Home", HitKind::NavHome, page_ == Page::Home, 0, -1);
    drawNavItem(114.0f, L"Active Widgets", HitKind::NavActiveWidgets, page_ == Page::ActiveWidgets || page_ == Page::EditWidget, 1, static_cast<int>(activeCount));
    drawNavItem(160.0f, L"Desktops", HitKind::NavDesktops, page_ == Page::Desktops, 1, -1);
    drawNavItem(h - 94.0f, L"Settings", HitKind::NavSettings, page_ == Page::Settings, 2, -1);

    DrawTextStr(
        rt,
        L"Sigue activo en iconos ocultos al cerrar.",
        footFmt.Get(),
        D2D1::RectF(20.0f, h - 46.0f, w - 18.0f, h - 12.0f),
        textSub.Get()
    );
}

void WidgetManagerWindow::DrawHomePage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const ClockTimeSnapshot& time,
    const MediaSnapshot& media
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, wallCard, wallBorder, cardBg, cardHov, border, accent;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.165f, 0.180f, 0.215f, 1.0f), wallCard.GetAddressOf()); // clean gray placeholder
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f), wallBorder.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.132f, 0.162f, 0.225f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f), accent.GetAddressOf());

    auto secTitleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto chevronFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 20.0f);
    auto cardTitleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f);
    auto pillFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto descFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 11.5f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false);

    const float padX = 30.0f;
    const float left = x0 + padX;
    const float right = x0 + w - padX;
    const float contentW = right - left;

    float y = 28.0f - scrollY_;

    // Section 1: Wallpapers (row of empty gray rounded cards)
    DrawTextStr(rt, L"Wallpapers", secTitleFmt.Get(), D2D1::RectF(left, y, left + 140.0f, y + 32.0f), textMain.Get());
    DrawTextStr(rt, L"›", chevronFmt.Get(), D2D1::RectF(left + 122.0f, y - 2.0f, left + 150.0f, y + 32.0f), textSub.Get());
    y += 46.0f;

    const float wallGap = 16.0f;
    const float wallCardW = (contentW - wallGap * 2.0f) / 3.0f;
    const float wallCardH = 148.0f;
    for (int i = 0; i < 3; ++i) {
        const float cx = left + i * (wallCardW + wallGap);
        const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(cx, y, cx + wallCardW, y + wallCardH), 14.0f, 14.0f);
        rt->FillRoundedRectangle(rr, wallCard.Get());
        rt->DrawRoundedRectangle(rr, wallBorder.Get(), 1.0f);
    }

    y += wallCardH + 30.0f;

    // Section 2: Widgets (Music Player hero card + 2x2 Clock grid)
    const D2D1_RECT_F widgetsHdrRect = D2D1::RectF(left, y, left + 140.0f, y + 32.0f);
    DrawTextStr(rt, L"Widgets", secTitleFmt.Get(), widgetsHdrRect, textMain.Get());
    DrawTextStr(rt, L"›", chevronFmt.Get(), D2D1::RectF(left + 92.0f, y - 2.0f, left + 120.0f, y + 32.0f), hoveredKind_ == HitKind::GoActiveWidgets ? accent.Get() : textSub.Get());
    hitRegions_.push_back({ widgetsHdrRect, HitKind::GoActiveWidgets, 0, 0 });
    y += 44.0f;

    // Featured Music Player row (three styles)
    const float gridGap = 16.0f;
    const float musicCardW = (contentW - gridGap * 2.0f) / 3.0f;
    const float musicCardH = 168.0f;
    MediaSnapshot previewMedia = media;
    if (!previewMedia.hasSession || previewMedia.title.empty()) {
        previewMedia.title = L"Disorder";
        previewMedia.artist = L"Joy Division";
        previewMedia.durationSeconds = 209.0;
        previewMedia.positionSeconds = 52.0;
        previewMedia.hasSession = true;
    }

    for (int m = 0; m < 3; ++m) {
        const auto mStyle = static_cast<MusicStyle>(m);
        const float mx = left + static_cast<float>(m) * (musicCardW + gridGap);
        const D2D1_RECT_F mCard = D2D1::RectF(mx, y, mx + musicCardW, y + musicCardH);
        const bool mHov = (hoveredKind_ == HitKind::AddMusicWidget && hoveredValue_ == m);
        rt->FillRoundedRectangle(D2D1::RoundedRect(mCard, 14.0f, 14.0f), mHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(mCard, 14.0f, 14.0f), mHov ? accent.Get() : border.Get(), mHov ? 1.6f : 1.0f);

        ClockConfig musicPreviewCfg{};
        musicPreviewCfg.kind = WidgetKind::Music;
        musicPreviewCfg.musicStyle = mStyle;
        musicPreviewCfg.opacity = 0.94f;
        MusicWidget::DrawMusicCard(
            rt,
            dwriteFactory_,
            D2D1::RectF(mCard.left + 14.0f, mCard.top + 12.0f, mCard.right - 14.0f, mCard.bottom - 38.0f),
            musicPreviewCfg,
            previewMedia,
            media.hasSession ? previewArtBitmap_.Get() : nullptr,
            media.hasSession ? previewBlurredBitmap_.Get() : nullptr,
            0,
            false,
            false,
            false,
            0.0f
        );

        std::wstring mLabel = std::wstring(L"+  Música · ") + MusicStyleName(mStyle);
        DrawTextStr(rt, mLabel, pillFmt.Get(), D2D1::RectF(mCard.left, mCard.bottom - 32.0f, mCard.right, mCard.bottom - 8.0f), mHov ? textMain.Get() : accent.Get());
        hitRegions_.push_back({ mCard, HitKind::AddMusicWidget, 0, m });
    }

    y += musicCardH + 16.0f;

    // 2x2 Clock styles grid
    const int cols = 2;
    const float cardW = (contentW - gridGap) / static_cast<float>(cols);
    const float cardH = 162.0f;

    for (int i = 0; i < 5; ++i) {
        const int c = i % cols;
        const int r = i / cols;
        const float cx = left + c * (cardW + gridGap);
        const float cy = y + r * (cardH + gridGap);
        const D2D1_RECT_F cRect = D2D1::RectF(cx, cy, cx + cardW, cy + cardH);
        const bool isHov = (hoveredKind_ == HitKind::AddWithStyle && hoveredValue_ == i);

        rt->FillRoundedRectangle(D2D1::RoundedRect(cRect, 14.0f, 14.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(cRect, 14.0f, 14.0f), isHov ? accent.Get() : border.Get(), isHov ? 1.6f : 1.0f);

        ClockConfig previewCfg{};
        previewCfg.style = static_cast<ClockStyle>(i);
        previewCfg.accentRgb = kAccentPalette[i].rgb;
        previewCfg.opacity = 0.88f;
        if (previewCfg.style == ClockStyle::SplitXL) {
            previewCfg.gridCols = 3;
            previewCfg.gridRows = 1;
            previewCfg.showSeconds = false;
        }
        const D2D1_RECT_F previewBounds = previewCfg.style == ClockStyle::SplitXL
            ? D2D1::RectF(cRect.left + 16.0f, cRect.top + 34.0f, cRect.left + 146.0f, cRect.top + 96.0f)
            : D2D1::RectF(cRect.left + 16.0f, cRect.top + 14.0f, cRect.left + 146.0f, cRect.bottom - 14.0f);
        ClockWidget::DrawClockCard(
            rt,
            dwriteFactory_,
            previewBounds,
            previewCfg,
            time,
            false,
            false,
            false
        );

        const float infoL = cRect.left + 162.0f;
        const float infoR = cRect.right - 18.0f;
        std::wstring wTitle = std::wstring(L"Reloj ") + ClockStyleName(previewCfg.style);
        DrawTextStr(rt, wTitle, cardTitleFmt.Get(), D2D1::RectF(infoL, cRect.top + 28.0f, infoR, cRect.top + 52.0f), textMain.Get());
        DrawTextStr(rt, kStyleDescriptions[i], descFmt.Get(), D2D1::RectF(infoL, cRect.top + 54.0f, infoR, cRect.top + 96.0f), textSub.Get());

        const D2D1_RECT_F addPill = D2D1::RectF(infoL, cRect.bottom - 48.0f, infoL + 98.0f, cRect.bottom - 20.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBg;
        rt->CreateSolidColorBrush(
            isHov ? D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.95f) : D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.18f),
            pillBg.GetAddressOf()
        );
        rt->FillRoundedRectangle(D2D1::RoundedRect(addPill, 7.0f, 7.0f), pillBg.Get());
        DrawTextStr(rt, L"+ Agregar", pillFmt.Get(), addPill, isHov ? textMain.Get() : accent.Get());

        hitRegions_.push_back({ cRect, HitKind::AddWithStyle, 0, i });
    }

    // Image widget card (2x2 to 10x4 cells)
    const float imgY = y + 3.0f * (cardH + gridGap);
    const float imgCardH = 112.0f;
    const D2D1_RECT_F imgRect = D2D1::RectF(left, imgY, right, imgY + imgCardH);
    const bool imgHov = (hoveredKind_ == HitKind::AddImageWidget);
    rt->FillRoundedRectangle(D2D1::RoundedRect(imgRect, 14.0f, 14.0f), imgHov ? cardHov.Get() : cardBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(imgRect, 14.0f, 14.0f), imgHov ? accent.Get() : border.Get(), imgHov ? 1.6f : 1.0f);

    ClockConfig imgPreviewCfg{};
    imgPreviewCfg.kind = WidgetKind::Image;
    imgPreviewCfg.opacity = 0.88f;
    ImageWidget::DrawImageCard(
        rt,
        dwriteFactory_,
        D2D1::RectF(imgRect.left + 14.0f, imgRect.top + 12.0f, imgRect.left + 130.0f, imgRect.bottom - 12.0f),
        imgPreviewCfg,
        nullptr,
        false,
        false,
        false
    );

    const float imgInfoL = imgRect.left + 146.0f;
    const float imgInfoR = imgRect.right - 18.0f;
    DrawTextStr(rt, L"Imagen personalizada", cardTitleFmt.Get(), D2D1::RectF(imgInfoL, imgRect.top + 16.0f, imgInfoR, imgRect.top + 40.0f), textMain.Get());
    DrawTextStr(rt, L"Elige una imagen (PNG, JPG, WEBP...) y cúbrela de 2×2 a 10×4 casillas.", descFmt.Get(), D2D1::RectF(imgInfoL, imgRect.top + 42.0f, imgInfoR, imgRect.top + 74.0f), textSub.Get());

    const D2D1_RECT_F imgPill = D2D1::RectF(imgInfoL, imgRect.bottom - 38.0f, imgInfoL + 130.0f, imgRect.bottom - 12.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> imgPillBg;
    rt->CreateSolidColorBrush(
        imgHov ? D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.95f) : D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.18f),
        imgPillBg.GetAddressOf()
    );
    rt->FillRoundedRectangle(D2D1::RoundedRect(imgPill, 7.0f, 7.0f), imgPillBg.Get());
    DrawTextStr(rt, L"+ Elegir imagen...", pillFmt.Get(), imgPill, imgHov ? textMain.Get() : accent.Get());
    hitRegions_.push_back({ imgRect, HitKind::AddImageWidget, 0, 0 });

    const float calendarY = imgY + imgCardH + 16.0f;
    const float calendarCardH = 136.0f;
    const D2D1_RECT_F calendarRect = D2D1::RectF(left, calendarY, right, calendarY + calendarCardH);
    const bool calendarHovered = (hoveredKind_ == HitKind::AddCalendarWidget);
    rt->FillRoundedRectangle(D2D1::RoundedRect(calendarRect, 14.0f, 14.0f), calendarHovered ? cardHov.Get() : cardBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(calendarRect, 14.0f, 14.0f), calendarHovered ? accent.Get() : border.Get(), calendarHovered ? 1.6f : 1.0f);

    ClockConfig calendarPreviewCfg{};
    calendarPreviewCfg.kind = WidgetKind::Calendar;
    calendarPreviewCfg.gridCols = 5;
    calendarPreviewCfg.gridRows = 4;
    calendarPreviewCfg.backgroundRgb = 0x263967;
    calendarPreviewCfg.opacity = 0.94f;
    CalendarWidget::DrawCalendarCard(
        rt,
        dwriteFactory_,
        D2D1::RectF(calendarRect.left + 12.0f, calendarRect.top + 10.0f, calendarRect.left + 220.0f, calendarRect.bottom - 10.0f),
        calendarPreviewCfg,
        false,
        false,
        false
    );

    const float calendarInfoLeft = calendarRect.left + 238.0f;
    DrawTextStr(rt, L"Calendario", cardTitleFmt.Get(), D2D1::RectF(calendarInfoLeft, calendarRect.top + 20.0f, right - 18.0f, calendarRect.top + 44.0f), textMain.Get());
    DrawTextStr(rt, L"Vista mensual con navegación y el día actual resaltado. Fondo opcional y personalizable.", descFmt.Get(), D2D1::RectF(calendarInfoLeft, calendarRect.top + 47.0f, right - 18.0f, calendarRect.top + 83.0f), textSub.Get());

    const D2D1_RECT_F calendarPill = D2D1::RectF(calendarInfoLeft, calendarRect.bottom - 40.0f, calendarInfoLeft + 122.0f, calendarRect.bottom - 12.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> calendarPillBg;
    rt->CreateSolidColorBrush(
        calendarHovered ? D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.95f) : D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.18f),
        calendarPillBg.GetAddressOf()
    );
    rt->FillRoundedRectangle(D2D1::RoundedRect(calendarPill, 7.0f, 7.0f), calendarPillBg.Get());
    DrawTextStr(rt, L"+ Agregar calendario", pillFmt.Get(), calendarPill, calendarHovered ? textMain.Get() : accent.Get());
    hitRegions_.push_back({ calendarRect, HitKind::AddCalendarWidget, 0, 0 });

    const float appY = calendarY + calendarCardH + 16.0f;
    const float appCardH = 120.0f;
    const D2D1_RECT_F appRect = D2D1::RectF(left, appY, right, appY + appCardH);
    const bool appHovered = hoveredKind_ == HitKind::AddAppWidget;
    rt->FillRoundedRectangle(D2D1::RoundedRect(appRect, 14.0f, 14.0f), appHovered ? cardHov.Get() : cardBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(appRect, 14.0f, 14.0f), appHovered ? accent.Get() : border.Get(), appHovered ? 1.6f : 1.0f);

    ClockConfig appPreviewCfg{};
    appPreviewCfg.kind = WidgetKind::App;
    appPreviewCfg.showBorder = false;
    AppWidget::DrawAppCard(rt, dwriteFactory_,
        D2D1::RectF(appRect.left + 18.0f, appRect.top + 16.0f, appRect.left + 106.0f, appRect.bottom - 16.0f),
        appPreviewCfg, nullptr, false, false, false);
    const float appInfoLeft = appRect.left + 126.0f;
    DrawTextStr(rt, L"Acceso directo · 1×1", cardTitleFmt.Get(), D2D1::RectF(appInfoLeft, appRect.top + 18.0f, right - 18.0f, appRect.top + 42.0f), textMain.Get());
    DrawTextStr(rt, L"Colócalo ahora y elige la aplicación después; también puedes soltar un .lnk y personalizar el icono.", descFmt.Get(),
        D2D1::RectF(appInfoLeft, appRect.top + 44.0f, right - 18.0f, appRect.top + 82.0f), textSub.Get());
    const D2D1_RECT_F appPill = D2D1::RectF(appInfoLeft, appRect.bottom - 38.0f, appInfoLeft + 164.0f, appRect.bottom - 12.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> appPillBg;
    rt->CreateSolidColorBrush(appHovered ? D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.95f) : D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.18f), appPillBg.GetAddressOf());
    rt->FillRoundedRectangle(D2D1::RoundedRect(appPill, 7.0f, 7.0f), appPillBg.Get());
    DrawTextStr(rt, L"+ Agregar App vacío", pillFmt.Get(), appPill, appHovered ? textMain.Get() : accent.Get());
    hitRegions_.push_back({ appRect, HitKind::AddAppWidget, 0, 0 });

    const float totalHeight = (appY + scrollY_) + appCardH + 22.0f;
    maxScrollY_ = std::max(0.0f, totalHeight - h);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScrollY_);
}

void WidgetManagerWindow::DrawActiveWidgetsPage(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const std::vector<ClockConfig>& widgets,
    const ClockTimeSnapshot& time
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, cardHov, border, accent, danger, btnBg;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.132f, 0.162f, 0.225f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.44f, 0.52f, 1.0f), danger.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.58f, 0.94f, 1.0f), btnBg.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto subFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 12.5f);
    auto nameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float padX = 30.0f;
    const float left = x0 + padX;
    const float right = x0 + w - padX;
    const float contentW = right - left;

    float y = 28.0f - scrollY_;
    DrawTextStr(rt, L"Active Widgets", titleFmt.Get(), D2D1::RectF(left, y, right - 150.0f, y + 32.0f), textMain.Get());

    const D2D1_RECT_F goHomeBtn = D2D1::RectF(right - 140.0f, y + 2.0f, right, y + 34.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(goHomeBtn, 8.0f, 8.0f), hoveredKind_ == HitKind::GoHome ? accent.Get() : btnBg.Get());
    DrawTextStr(rt, L"+ Agregar en Home", btnFmt.Get(), goHomeBtn, textMain.Get());
    hitRegions_.push_back({ goHomeBtn, HitKind::GoHome, 0, 0 });

    y += 34.0f;
    DrawTextStr(rt, L"Haz click en cualquier widget activo para editar su diseño y opciones.", subFmt.Get(), D2D1::RectF(left, y, right, y + 22.0f), textSub.Get());
    y += 36.0f;

    if (widgets.empty()) {
        const D2D1_RECT_F emptyBox = D2D1::RectF(left, y + 32.0f, right, y + 260.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(emptyBox, 16.0f, 16.0f), cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(emptyBox, 16.0f, 16.0f), border.Get(), 1.0f);

        auto emptyTitle = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
        auto emptySub = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 13.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawTextStr(rt, L"No tienes widgets activos en el escritorio", emptyTitle.Get(), D2D1::RectF(emptyBox.left, emptyBox.top + 64.0f, emptyBox.right, emptyBox.top + 96.0f), textMain.Get());
        DrawTextStr(rt, L"VoidShell sigue ejecutándose en iconos ocultos. Agrega un widget desde Home.", emptySub.Get(), D2D1::RectF(emptyBox.left, emptyBox.top + 96.0f, emptyBox.right, emptyBox.top + 124.0f), textSub.Get());

        const float btnW = 160.0f;
        const float cx = (emptyBox.left + emptyBox.right) * 0.5f;
        const D2D1_RECT_F cta = D2D1::RectF(cx - btnW * 0.5f, emptyBox.top + 144.0f, cx + btnW * 0.5f, emptyBox.top + 180.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(cta, 9.0f, 9.0f), btnBg.Get());
        DrawTextStr(rt, L"Explorar en Home", btnFmt.Get(), cta, textMain.Get());
        hitRegions_.push_back({ cta, HitKind::GoHome, 0, 0 });
        maxScrollY_ = 0.0f;
        scrollY_ = 0.0f;
        return;
    }

    const float gap = 16.0f;
    const int cols = 2;
    const float cardW = (contentW - gap) / static_cast<float>(cols);
    const float cardH = 148.0f;

    for (std::size_t i = 0; i < widgets.size(); ++i) {
        const auto& item = widgets[i];
        const int c = static_cast<int>(i) % cols;
        const int r = static_cast<int>(i) / cols;
        const float cx = left + c * (cardW + gap);
        const float cy = y + r * (cardH + gap);
        const D2D1_RECT_F cRect = D2D1::RectF(cx, cy, cx + cardW, cy + cardH);
        const bool isHov = (hoveredKind_ == HitKind::OpenEditWidget && hoveredId_ == item.id);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> itemAccent;
        rt->CreateSolidColorBrush(
            item.kind == WidgetKind::Clock ? ClockWidget::RgbToColorF(item.accentRgb, 1.0f)
                : (item.kind == WidgetKind::Calendar ? ClockWidget::RgbToColorF(item.backgroundRgb, 1.0f)
                                                     : D2D1::ColorF(0.92f, 0.94f, 0.97f, 1.0f)),
            itemAccent.GetAddressOf()
        );

        rt->FillRoundedRectangle(D2D1::RoundedRect(cRect, 14.0f, 14.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(cRect, 14.0f, 14.0f), isHov ? itemAccent.Get() : border.Get(), isHov ? 1.6f : 1.0f);

        if (item.kind == WidgetKind::Music) {
            MusicWidget::DrawMusicCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(cRect.left + 12.0f, cRect.top + 22.0f, cRect.left + 144.0f, cRect.bottom - 22.0f),
                item,
                MediaSnapshot{},
                nullptr,
                nullptr,
                0,
                false,
                false,
                false,
                0.0f
            );
        } else if (item.kind == WidgetKind::Image) {
            ImageWidget::DrawImageCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(cRect.left + 14.0f, cRect.top + 14.0f, cRect.left + 132.0f, cRect.bottom - 14.0f),
                item,
                nullptr,
                false,
                false,
                false
            );
        } else if (item.kind == WidgetKind::Calendar) {
            CalendarWidget::DrawCalendarCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(cRect.left + 14.0f, cRect.top + 14.0f, cRect.left + 132.0f, cRect.bottom - 14.0f),
                item,
                false,
                false,
                false
            );
        } else if (item.kind == WidgetKind::App) {
            AppWidget::DrawAppCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(cRect.left + 28.0f, cRect.top + 18.0f, cRect.left + 126.0f, cRect.bottom - 18.0f),
                item,
                nullptr,
                false,
                false,
                false
            );
        } else {
            ClockWidget::DrawClockCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(cRect.left + 14.0f, cRect.top + 14.0f, cRect.left + 132.0f, cRect.bottom - 14.0f),
                item,
                time,
                false,
                false,
                false
            );
        }

        const float infoL = cRect.left + 154.0f;
        const float infoR = cRect.right - 36.0f;
        DrawTextStr(rt, item.name, nameFmt.Get(), D2D1::RectF(infoL, cRect.top + 22.0f, infoR, cRect.top + 46.0f), textMain.Get());

        wchar_t meta1[80]{};
        if (item.kind == WidgetKind::Music) {
            std::swprintf(meta1, 80, L"Estilo: %s", MusicStyleName(item.musicStyle));
        } else if (item.kind == WidgetKind::Calendar) {
            std::swprintf(meta1, 80, L"Vista mensual");
        } else if (item.kind == WidgetKind::Image) {
            const std::wstring fileName = ImageWidget::FileNameFromPath(item.imagePath);
            if (fileName.empty()) {
                std::swprintf(meta1, 80, L"Imagen: sin archivo");
            } else {
                std::swprintf(meta1, 80, L"Imagen: %.50s", fileName.c_str());
            }
        } else if (item.kind == WidgetKind::App) {
            const std::wstring targetName = ImageWidget::FileNameFromPath(item.appTargetPath);
            std::swprintf(meta1, 80, L"App: %.50s", targetName.empty() ? L"sin acceso directo" : targetName.c_str());
        } else {
            std::swprintf(meta1, 80, L"Estilo: %s", ClockStyleName(item.style));
        }
        DrawTextStr(rt, meta1, subFmt.Get(), D2D1::RectF(infoL, cRect.top + 50.0f, infoR, cRect.top + 70.0f), textSub.Get());

        wchar_t meta2[80]{};
        std::swprintf(meta2, 80, L"Tamaño: %d×%d  ·  Celda (%d,%d)", item.gridCols, item.gridRows, item.gridCol, item.gridRow);
        DrawTextStr(rt, meta2, subFmt.Get(), D2D1::RectF(infoL, cRect.top + 72.0f, infoR, cRect.top + 92.0f), textSub.Get());

        // "Editar ›" badge
        const D2D1_RECT_F editPill = D2D1::RectF(infoL, cRect.bottom - 42.0f, infoL + 84.0f, cRect.bottom - 16.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBg;
        rt->CreateSolidColorBrush(
            item.kind == WidgetKind::Clock ? ClockWidget::RgbToColorF(item.accentRgb, isHov ? 0.30f : 0.16f)
                : (item.kind == WidgetKind::Calendar ? ClockWidget::RgbToColorF(item.backgroundRgb, isHov ? 0.30f : 0.16f)
                                                     : D2D1::ColorF(0.92f, 0.94f, 0.97f, isHov ? 0.30f : 0.16f)),
            pillBg.GetAddressOf()
        );
        rt->FillRoundedRectangle(D2D1::RoundedRect(editPill, 7.0f, 7.0f), pillBg.Get());
        DrawTextStr(rt, L"Editar ›", btnFmt.Get(), editPill, isHov ? textMain.Get() : itemAccent.Get());

        hitRegions_.push_back({ cRect, HitKind::OpenEditWidget, item.id, 0 });

        // Quick delete ×
        const D2D1_RECT_F delRect = D2D1::RectF(cRect.right - 34.0f, cRect.top + 10.0f, cRect.right - 8.0f, cRect.top + 36.0f);
        const bool delHov = (hoveredKind_ == HitKind::DeleteWidget && hoveredId_ == item.id);
        DrawTextStr(rt, L"×", nameFmt.Get(), delRect, delHov ? danger.Get() : textSub.Get());
        hitRegions_.push_back({ delRect, HitKind::DeleteWidget, item.id, 0 });
    }

    const int rows = static_cast<int>((widgets.size() + cols - 1) / cols);
    const float totalHeight = (y + scrollY_) + rows * (cardH + gap) + 24.0f;
    maxScrollY_ = std::max(0.0f, totalHeight - h);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScrollY_);
}

void WidgetManagerWindow::DrawDesktopsPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textMain, textSub, cardBg, cardHov, border, accent, danger;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.132f, 0.162f, 0.225f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.56f, 0.62f, 1.0f), danger.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto nameFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f);
    auto descFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 12.0f);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float left = x0 + 30.0f;
    const float right = x0 + w - 30.0f;
    DrawTextStr(rt, L"Desktops", titleFmt.Get(), D2D1::RectF(left, 24.0f, right, 58.0f), textMain.Get());

    auto drawTopButton = [&](float bx, float width, const wchar_t* label, HitKind kind) {
        const D2D1_RECT_F rect = D2D1::RectF(bx, 72.0f, bx + width, 110.0f);
        const bool hovered = hoveredKind_ == kind;
        rt->FillRoundedRectangle(D2D1::RoundedRect(rect, 8.0f, 8.0f), hovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, 8.0f, 8.0f), hovered ? accent.Get() : border.Get(), 1.0f);
        DrawTextStr(rt, label, btnFmt.Get(), rect, hovered ? accent.Get() : textMain.Get());
        hitRegions_.push_back({ rect, kind, 0, 0 });
    };
    drawTopButton(left, 150.0f, L"+ Guardar diseño", HitKind::SaveDesktop);
    drawTopButton(left + 162.0f, 142.0f, L"Importar .rar", HitKind::ImportDesktop);

    const auto designs = callbacks_.getDesktopDesigns ? callbacks_.getDesktopDesigns() : std::vector<DesktopDesign>{};
    const float firstY = 124.0f;
    const float rowHeight = 104.0f;
    const float cardHeight = 92.0f;
    for (std::size_t i = 0; i < designs.size(); ++i) {
        const float y = firstY + static_cast<float>(i) * rowHeight - scrollY_;
        if (y + cardHeight < 116.0f || y > h) {
            continue;
        }
        const auto& design = designs[i];
        const D2D1_RECT_F card = D2D1::RectF(left, y, right, y + cardHeight);
        const bool rowHovered = hoveredId_ == static_cast<std::uint32_t>(i + 1);
        rt->FillRoundedRectangle(D2D1::RoundedRect(card, 11.0f, 11.0f), rowHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 11.0f, 11.0f), rowHovered ? accent.Get() : border.Get(), 1.0f);

        const float buttonsWidth = 294.0f;
        const float infoRight = right - buttonsWidth - 20.0f;
        DrawTextStr(rt, design.name, nameFmt.Get(), D2D1::RectF(left + 18.0f, y + 16.0f, infoRight, y + 40.0f), textMain.Get());
        const std::wstring count = std::to_wstring(design.widgetCount) +
            (design.widgetCount == 1 ? L" widget guardado" : L" widgets guardados");
        DrawTextStr(rt, count, descFmt.Get(), D2D1::RectF(left + 18.0f, y + 46.0f, infoRight, y + 68.0f), textSub.Get());

        auto drawAction = [&](float bx, float width, const wchar_t* label, HitKind kind, ID2D1Brush* fg) {
            const D2D1_RECT_F rect = D2D1::RectF(bx, y + 28.0f, bx + width, y + 64.0f);
            const bool hovered = hoveredKind_ == kind && hoveredId_ == static_cast<std::uint32_t>(i + 1);
            rt->FillRoundedRectangle(D2D1::RoundedRect(rect, 7.0f, 7.0f), hovered ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, 7.0f, 7.0f), hovered ? accent.Get() : border.Get(), 1.0f);
            DrawTextStr(rt, label, btnFmt.Get(), rect, hovered ? accent.Get() : fg);
            hitRegions_.push_back({ rect, kind, static_cast<std::uint32_t>(i + 1), 0, design.name });
        };
        const float actionX = right - buttonsWidth;
        drawAction(actionX, 100.0f, L"Aplicar", HitKind::ApplyDesktop, textMain.Get());
        drawAction(actionX + 108.0f, 94.0f, L"Exportar", HitKind::ExportDesktop, textMain.Get());
        drawAction(actionX + 210.0f, 84.0f, L"Borrar", HitKind::DeleteDesktop, danger.Get());
    }

    if (designs.empty()) {
        DrawTextStr(rt, L"Todavía no hay diseños guardados. Guarda la distribución actual para crear uno.",
            descFmt.Get(), D2D1::RectF(left, 142.0f, right, 180.0f), textSub.Get());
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
    rt->CreateSolidColorBrush(D2D1::ColorF(0.045f, 0.055f, 0.075f, 1.0f), stageBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.045f), dotBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.132f, 0.162f, 0.225f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f), border.GetAddressOf());
    const bool hasAccent = (selected.kind == WidgetKind::Clock);
    const bool isCalendar = (selected.kind == WidgetKind::Calendar);
    const bool isSplitXL = hasAccent && selected.style == ClockStyle::SplitXL;
    rt->CreateSolidColorBrush(
        hasAccent ? ClockWidget::RgbToColorF(selected.accentRgb, 1.0f)
            : (isCalendar ? ClockWidget::RgbToColorF(selected.backgroundRgb, 1.0f)
                          : D2D1::ColorF(0.92f, 0.94f, 0.97f, 1.0f)),
        accent.GetAddressOf()
    );
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.12f, 0.15f, 1.0f), dangerBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.56f, 0.62f, 1.0f), dangerText.GetAddressOf());

    const bool isMusic = (selected.kind == WidgetKind::Music);
    const bool isImage = (selected.kind == WidgetKind::Image);
    const bool isApp = (selected.kind == WidgetKind::App);
    const float pad = 30.0f;
    const float left = x0 + pad;
    const float right = x0 + w - pad;
    const float contentW = right - left;

    auto backFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 12.5f);
    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.0f);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto valFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 20.0f);

    // Back button + header
    const D2D1_RECT_F backRect = D2D1::RectF(left, 18.0f, left + 185.0f, 44.0f);
    DrawTextStr(rt, L"‹  Volver a Active Widgets", backFmt.Get(), backRect, hoveredKind_ == HitKind::BackToActive ? accent.Get() : textSub.Get());
    hitRegions_.push_back({ backRect, HitKind::BackToActive, 0, 0 });

    wchar_t heading[128]{};
    if (isMusic) {
        std::swprintf(heading, 128, L"Editando %s  ·  %s", selected.name.c_str(), MusicStyleName(selected.musicStyle));
    } else if (isImage) {
        std::swprintf(heading, 128, L"Editando %s  ·  Imagen (%d×%d)", selected.name.c_str(), selected.gridCols, selected.gridRows);
    } else if (isCalendar) {
        std::swprintf(heading, 128, L"Editando %s  ·  Calendario", selected.name.c_str());
    } else if (isApp) {
        std::swprintf(heading, 128, L"Editando %s  ·  App (1×1)", selected.name.c_str());
    } else {
        std::swprintf(heading, 128, L"Editando %s  ·  %s", selected.name.c_str(), ClockStyleName(selected.style));
    }
    DrawTextStr(rt, heading, titleFmt.Get(), D2D1::RectF(left, 44.0f, right, 74.0f), textMain.Get());

    // Live preview stage
    const D2D1_RECT_F stageRect = D2D1::RectF(left, 82.0f, right, 272.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), stageBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), border.Get(), 1.0f);

    for (float gx = stageRect.left + 24.0f; gx < stageRect.right - 12.0f; gx += 26.0f) {
        for (float gy = stageRect.top + 20.0f; gy < stageRect.bottom - 12.0f; gy += 26.0f) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), 1.0f, 1.0f), dotBrush.Get());
        }
    }

    SIZE cellSize = callbacks_.getCellSize ? callbacks_.getCellSize() : SIZE{ 76, 98 };
    const float rawW = static_cast<float>(std::max<LONG>(48, cellSize.cx) * selected.gridCols);
    const float rawH = static_cast<float>(std::max<LONG>(48, cellSize.cy) * selected.gridRows);
    const float maxPrevW = contentW - 60.0f;
    const float maxPrevH = (stageRect.bottom - stageRect.top) - 24.0f;
    const float prevScale = std::min(1.0f, std::min(maxPrevW / rawW, maxPrevH / rawH));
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
        auto appIcon = AppWidget::LoadIconBitmap(rt, selected);
        AppWidget::DrawAppCard(rt, dwriteFactory_, prevBounds, selected, appIcon.Get(), false, false, false);
    } else {
        ClockWidget::DrawClockCard(rt, dwriteFactory_, prevBounds, selected, time, false, false, false);
    }

    float y = stageRect.bottom + 18.0f;

    const wchar_t* sectionTitle = isImage ? L"IMAGEN Y AJUSTE"
        : (isApp ? L"ACCESO DIRECTO E ICONO"
            : (isCalendar ? L"VISTA DEL CALENDARIO" : L"ESTILO DE DISEÑO"));
    DrawTextStr(rt, sectionTitle, secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 22.0f;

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
            rt->DrawRoundedRectangle(D2D1::RoundedRect(appButtons[i], 8.0f, 8.0f), isHov ? accent.Get() : border.Get(), isHov ? 1.5f : 1.0f);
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
            rt->FillRoundedRectangle(D2D1::RoundedRect(fitRect, 7.0f, 7.0f), fitHovered ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(fitRect, 7.0f, 7.0f), fitActive ? accent.Get() : border.Get(), fitActive ? 1.5f : 1.0f);
            DrawTextStr(rt, fitLabels[i], lblFmt.Get(), fitRect, fitActive ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ fitRect, HitKind::AppIconFitOption, selected.id, i });
        }
        const D2D1_RECT_F insetRect = D2D1::RectF(
            left + 3.0f * (fitWidth + fitGap), y + 102.0f,
            left + 3.0f * (fitWidth + fitGap) + fitWidth, y + 130.0f
        );
        const bool insetHovered = hoveredKind_ == HitKind::ToggleAppIconInset;
        rt->FillRoundedRectangle(D2D1::RoundedRect(insetRect, 7.0f, 7.0f), insetHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(insetRect, 7.0f, 7.0f), selected.appIconInset ? accent.Get() : border.Get(), selected.appIconInset ? 1.5f : 1.0f);
        DrawTextStr(rt, selected.appIconInset ? L"Imagen reducida: Sí" : L"Imagen reducida: No",
            lblFmt.Get(), insetRect, selected.appIconInset ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ insetRect, HitKind::ToggleAppIconInset, selected.id, 0 });
        const D2D1_RECT_F backgroundRect = D2D1::RectF(left, y + 138.0f, left + 140.0f, y + 168.0f);
        const bool backgroundHovered = hoveredKind_ == HitKind::ToggleShowBackground;
        rt->FillRoundedRectangle(D2D1::RoundedRect(backgroundRect, 7.0f, 7.0f), backgroundHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(backgroundRect, 7.0f, 7.0f), selected.showBackground ? accent.Get() : border.Get(), selected.showBackground ? 1.5f : 1.0f);
        DrawTextStr(rt, selected.showBackground ? L"Fondo: Sí" : L"Fondo: No", lblFmt.Get(), backgroundRect, selected.showBackground ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ backgroundRect, HitKind::ToggleShowBackground, selected.id, 0 });
        const D2D1_RECT_F backgroundColorRect = D2D1::RectF(left + 150.0f, y + 138.0f, right, y + 168.0f);
        const bool colorHovered = hoveredKind_ == HitKind::PickAppBackground;
        rt->FillRoundedRectangle(D2D1::RoundedRect(backgroundColorRect, 7.0f, 7.0f), colorHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(backgroundColorRect, 7.0f, 7.0f), colorHovered ? accent.Get() : border.Get(), colorHovered ? 1.5f : 1.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> appBackgroundColor;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.appBackgroundRgb, 1.0f), appBackgroundColor.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(backgroundColorRect.left + 15.0f, (backgroundColorRect.top + backgroundColorRect.bottom) * 0.5f), 7.0f, 7.0f), appBackgroundColor.Get());
        DrawTextStr(rt, L"Color del fondo...", lblFmt.Get(),
            D2D1::RectF(backgroundColorRect.left + 28.0f, backgroundColorRect.top, backgroundColorRect.right - 4.0f, backgroundColorRect.bottom),
            colorHovered ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ backgroundColorRect, HitKind::PickAppBackground, selected.id, 0 });
        y += 184.0f;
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
        rt->DrawRoundedRectangle(D2D1::RoundedRect(changeRect, 8.0f, 8.0f), changeHov ? accent.Get() : border.Get(), changeHov ? 1.5f : 1.0f);
        DrawTextStr(rt, L"Cambiar imagen...", lblFmt.Get(), changeRect, changeHov ? textMain.Get() : accent.Get());
        hitRegions_.push_back({ changeRect, HitKind::PickImage, selected.id, 0 });

        rt->FillRoundedRectangle(D2D1::RoundedRect(clearRect, 8.0f, 8.0f), cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(clearRect, 8.0f, 8.0f), border.Get(), 1.0f);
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
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isActive ? accent.Get() : border.Get(), isActive ? 1.5f : 1.0f);
            DrawTextStr(rt, labels[i], lblFmt.Get(), r, isActive ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ r, hitKind, selected.id, isFitOption ? i : 0 });
        }
        y += 124.0f;
    } else if (isMusic) {
        const float gap = 14.0f;
        const float styleCardW = (contentW - gap * 2.0f) / 3.0f;
        const float styleCardH = 104.0f;
        for (int i = 0; i < 3; ++i) {
            const auto mStyle = static_cast<MusicStyle>(i);
            const D2D1_RECT_F sRect = D2D1::RectF(left + i * (styleCardW + gap), y, left + i * (styleCardW + gap) + styleCardW, y + styleCardH);
            const bool isActive = (selected.musicStyle == mStyle);
            const bool isHov = (hoveredKind_ == HitKind::MusicStyleOption && hoveredValue_ == i);

            rt->FillRoundedRectangle(D2D1::RoundedRect(sRect, 10.0f, 10.0f), isHov ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(sRect, 10.0f, 10.0f), isActive ? accent.Get() : border.Get(), isActive ? 1.8f : 1.0f);

            ClockConfig thumbCfg = selected;
            thumbCfg.musicStyle = mStyle;
            MusicWidget::DrawMusicCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(sRect.left + 44.0f, sRect.top + 6.0f, sRect.right - 44.0f, sRect.bottom - 24.0f),
                thumbCfg,
                media,
                previewArtBitmap_.Get(),
                previewBlurredBitmap_.Get(),
                0,
                false,
                false,
                false,
                0.0f
            );

            DrawTextStr(rt, MusicStyleName(mStyle), lblFmt.Get(), D2D1::RectF(sRect.left, sRect.bottom - 24.0f, sRect.right, sRect.bottom - 4.0f), isActive ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ sRect, HitKind::MusicStyleOption, selected.id, i });
        }
        y += styleCardH + 20.0f;
    } else if (isCalendar) {
        DrawTextStr(rt, L"Usa las flechas del widget para cambiar el mes.", backFmt.Get(), D2D1::RectF(left, y, right, y + 24.0f), textSub.Get());
        y += 30.0f;
    } else {
        const float gap = 14.0f;
        const float styleCardW = (contentW - gap * 4.0f) / 5.0f;
        const float styleCardH = 104.0f;
        for (int i = 0; i < 5; ++i) {
            const auto style = static_cast<ClockStyle>(i);
            const D2D1_RECT_F sRect = D2D1::RectF(left + i * (styleCardW + gap), y, left + i * (styleCardW + gap) + styleCardW, y + styleCardH);
            const bool isActive = (selected.style == style);
            const bool isHov = (hoveredKind_ == HitKind::StyleOption && hoveredValue_ == i);

            rt->FillRoundedRectangle(D2D1::RoundedRect(sRect, 10.0f, 10.0f), isHov ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(sRect, 10.0f, 10.0f), isActive ? accent.Get() : border.Get(), isActive ? 1.8f : 1.0f);

            ClockConfig thumbCfg = selected;
            thumbCfg.style = style;
            thumbCfg.opacity = 0.85f;
            thumbCfg.showDate = false;
            ClockWidget::DrawClockCard(
                rt,
                dwriteFactory_,
                D2D1::RectF(sRect.left + 10.0f, sRect.top + 8.0f, sRect.right - 10.0f, sRect.bottom - 24.0f),
                thumbCfg,
                time,
                false,
                false,
                false
            );

            DrawTextStr(rt, ClockStyleName(style), lblFmt.Get(), D2D1::RectF(sRect.left, sRect.bottom - 24.0f, sRect.right, sRect.bottom - 4.0f), isActive ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ sRect, HitKind::StyleOption, selected.id, i });
        }
        y += styleCardH + 20.0f;
    }

    // Accent (solo relojes) + Opacity
    const float halfW = (contentW - 28.0f) * 0.5f;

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
            rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 7.0f, 7.0f), hovered ? accent.Get() : border.Get(), hovered ? 1.5f : 1.0f);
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
            if (isActive || isHov) {
                rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 15.0f, 15.0f), textMain.Get(), isActive ? 2.0f : 1.0f);
            }
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 11.0f, 11.0f), swBrush.Get());
            hitRegions_.push_back({ D2D1::RectF(cx - 16.0f, cy - 16.0f, cx + 16.0f, cy + 16.0f), HitKind::AccentSwatch, selected.id, i });
        }

        const D2D1_RECT_F customRect = D2D1::RectF(left + halfW - 104.0f, y + 25.0f, left + halfW, y + 55.0f);
        const bool customHovered = (hoveredKind_ == HitKind::PickAccentColor);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(customRect, 7.0f, 7.0f),
            customHovered ? cardHov.Get() : cardBg.Get()
        );
        rt->DrawRoundedRectangle(D2D1::RoundedRect(customRect, 7.0f, 7.0f), border.Get(), 1.0f);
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
        rt->DrawRoundedRectangle(D2D1::RoundedRect(toggleRect, 7.0f, 7.0f), selected.showBackground ? accent.Get() : border.Get(), selected.showBackground ? 1.5f : 1.0f);
        DrawTextStr(rt, selected.showBackground ? L"Fondo: Sí" : L"Fondo: No", lblFmt.Get(), toggleRect, selected.showBackground ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ toggleRect, HitKind::ToggleShowBackground, selected.id, 0 });

        const D2D1_RECT_F colorRect = D2D1::RectF(left + 120.0f, y + 25.0f, left + halfW, y + 56.0f);
        const bool colorHovered = (hoveredKind_ == HitKind::PickCalendarBackground);
        rt->FillRoundedRectangle(D2D1::RoundedRect(colorRect, 7.0f, 7.0f), colorHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(colorRect, 7.0f, 7.0f), border.Get(), 1.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundColorBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.backgroundRgb, 1.0f), backgroundColorBrush.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(colorRect.left + 16.0f, (colorRect.top + colorRect.bottom) * 0.5f), 7.0f, 7.0f), backgroundColorBrush.Get());
        DrawTextStr(rt, L"Color...", valFmt.Get(), D2D1::RectF(colorRect.left + 29.0f, colorRect.top, colorRect.right - 5.0f, colorRect.bottom), textMain.Get());
        hitRegions_.push_back({ colorRect, HitKind::PickCalendarBackground, selected.id, 0 });

        DrawTextStr(rt, L"COLOR PRINCIPAL DE FUENTE", secFmt.Get(), D2D1::RectF(left, y + 63.0f, left + halfW, y + 81.0f), textSub.Get());
        const D2D1_RECT_F fontColorRect = D2D1::RectF(left, y + 86.0f, left + halfW, y + 117.0f);
        const bool fontColorHovered = (hoveredKind_ == HitKind::PickCalendarFont);
        rt->FillRoundedRectangle(D2D1::RoundedRect(fontColorRect, 7.0f, 7.0f), fontColorHovered ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(fontColorRect, 7.0f, 7.0f), border.Get(), 1.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fontColorBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.calendarFontRgb, 1.0f), fontColorBrush.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fontColorRect.left + 16.0f, (fontColorRect.top + fontColorRect.bottom) * 0.5f), 7.0f, 7.0f), fontColorBrush.Get());
        DrawTextStr(rt, L"Elegir color de fuente...", valFmt.Get(), D2D1::RectF(fontColorRect.left + 29.0f, fontColorRect.top, fontColorRect.right - 5.0f, fontColorRect.bottom), textMain.Get());
        hitRegions_.push_back({ fontColorRect, HitKind::PickCalendarFont, selected.id, 0 });
    }

    const float opLeft = left + halfW + 28.0f;
    const float opTrackLeft = (hasAccent || isCalendar) ? opLeft : left;
    if (!hasAccent && !isCalendar && !isApp) {
        DrawTextStr(
            rt,
            L"ESTILO NEUTRO (SIN ACENTO)",
            secFmt.Get(),
            D2D1::RectF(left, y, left + halfW, y + 18.0f),
            textSub.Get()
        );
    }
    DrawTextStr(rt, L"OPACIDAD", secFmt.Get(), D2D1::RectF(opTrackLeft, y, right - 48.0f, y + 18.0f), textSub.Get());
    wchar_t opText[16]{};
    std::swprintf(opText, 16, L"%d%%", static_cast<int>(selected.opacity * 100.0f + 0.5f));
    DrawTextStr(rt, opText, valFmt.Get(), D2D1::RectF(right - 50.0f, y, right, y + 18.0f), textMain.Get());

    opacityTrackRect_ = D2D1::RectF(opTrackLeft, y + 37.0f, right, y + 43.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), trackBrush.GetAddressOf());
    rt->FillRoundedRectangle(D2D1::RoundedRect(opacityTrackRect_, 3.0f, 3.0f), trackBrush.Get());

    const float opFrac = std::clamp((selected.opacity - 0.25f) / (0.96f - 0.25f), 0.0f, 1.0f);
    const float knobX = opacityTrackRect_.left + (opacityTrackRect_.right - opacityTrackRect_.left) * opFrac;
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(opacityTrackRect_.left, opacityTrackRect_.top, knobX, opacityTrackRect_.bottom), 3.0f, 3.0f), accent.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, (opacityTrackRect_.top + opacityTrackRect_.bottom) * 0.5f), 8.0f, 8.0f), textMain.Get());
    hitRegions_.push_back({ D2D1::RectF(opacityTrackRect_.left - 6.0f, opacityTrackRect_.top - 12.0f, opacityTrackRect_.right + 6.0f, opacityTrackRect_.bottom + 12.0f), HitKind::OpacitySlider, selected.id, 0 });

    // Tamaño (sliders discretos) + Opciones
    y += isCalendar ? 128.0f : 64.0f;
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
        const int szCount = isCalendar ? 3 : ((isMusic || isSplitXL) ? 5 : 4);
        const SizePreset* szPresets = isCalendar
            ? kCalendarSizePresets
            : (isMusic ? kMusicSizePresets : (isSplitXL ? kClockXlSizePresets : kClockSizePresets));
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
            L"TAMAÑO EN CUADRÍCULA", sizeLabel, sizeLabel,
            accent.Get(), textMain.Get(), textSub.Get(), secFmt.Get(), valFmt.Get(),
            HitKind::SizeSlider, selected.id
        );

        if (!isMusic && !isCalendar && !isApp) {
            DrawTextStr(rt, L"OPCIONES", secFmt.Get(), D2D1::RectF(opLeft, y, right, y + 18.0f), textSub.Get());
            struct ToggleItem {
                HitKind kind;
                const wchar_t* label;
                bool on;
            };
            const ToggleItem toggles[5] = {
                { HitKind::Toggle24Hour,         L"24 h",     selected.use24Hour },
                { isSplitXL ? HitKind::CycleClockBorderWidth : HitKind::ToggleSeconds,
                  isSplitXL ? L"Grosor" : L"Segundos",
                  isSplitXL ? selected.clockBorderWidth > 0 : selected.showSeconds },
                { HitKind::ToggleDate,           L"Fecha",    selected.showDate },
                { HitKind::ToggleShowBorder,     L"Borde",    selected.showBorder },
                { HitKind::ToggleShowBackground, L"Fondo",    selected.showBackground }
            };
            const float tgGap = 8.0f;
            const float firstRowW = (halfW - tgGap * 2.0f) / 3.0f;
            const float secondRowW = (halfW - tgGap) / 2.0f;
            for (int i = 0; i < 5; ++i) {
                const bool firstRow = i < 3;
                const float tgW = firstRow ? firstRowW : secondRowW;
                const float x = firstRow
                    ? opLeft + i * (tgW + tgGap)
                    : opLeft + (i - 3) * (tgW + tgGap);
                const float top = y + (firstRow ? 22.0f : 54.0f);
                const D2D1_RECT_F r = D2D1::RectF(x, top, x + tgW, top + 28.0f);
                const bool isHov = (hoveredKind_ == toggles[i].kind);
                rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
                rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), toggles[i].on ? accent.Get() : border.Get(), toggles[i].on ? 1.5f : 1.0f);
                wchar_t thicknessLabel[24]{};
                const wchar_t* toggleLabel = toggles[i].label;
                if (isSplitXL && i == 1) {
                    std::swprintf(thicknessLabel, 24, L"Grosor %d px", selected.clockBorderWidth);
                    toggleLabel = thicknessLabel;
                }
                DrawTextStr(rt, toggleLabel, lblFmt.Get(), r, toggles[i].on ? textMain.Get() : textSub.Get());
                hitRegions_.push_back({ r, toggles[i].kind, selected.id, 0 });
            }
        } else if (isMusic) {
            DrawTextStr(rt, L"FONDO Y APARIENCIA", secFmt.Get(), D2D1::RectF(opLeft, y, right, y + 18.0f), textSub.Get());
            const D2D1_RECT_F blurToggle = D2D1::RectF(opLeft, y + 24.0f, right, y + 56.0f);
            const bool isHov = (hoveredKind_ == HitKind::ToggleBlurBg);
            rt->FillRoundedRectangle(D2D1::RoundedRect(blurToggle, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(blurToggle, 8.0f, 8.0f), selected.blurArtBackground ? accent.Get() : border.Get(), selected.blurArtBackground ? 1.5f : 1.0f);
            DrawTextStr(rt, selected.blurArtBackground ? L"Portada difuminada: Activa" : L"Portada difuminada: Inactiva", lblFmt.Get(), blurToggle, selected.blurArtBackground ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ blurToggle, HitKind::ToggleBlurBg, selected.id, 0 });
        } else if (isCalendar) {
            DrawTextStr(rt, L"VISTA MENSUAL", secFmt.Get(), D2D1::RectF(opLeft, y, right, y + 18.0f), textSub.Get());
            DrawTextStr(rt, L"El día actual se resalta automáticamente.", backFmt.Get(), D2D1::RectF(opLeft, y + 22.0f, right, y + 52.0f), textSub.Get());
            const D2D1_RECT_F borderToggle = D2D1::RectF(opLeft, y + 60.0f, right, y + 92.0f);
            const bool borderHovered = hoveredKind_ == HitKind::ToggleShowBorder;
            rt->FillRoundedRectangle(D2D1::RoundedRect(borderToggle, 8.0f, 8.0f), borderHovered ? cardHov.Get() : cardBg.Get());
            rt->DrawRoundedRectangle(D2D1::RoundedRect(borderToggle, 8.0f, 8.0f), selected.showBorder ? accent.Get() : border.Get(), selected.showBorder ? 1.5f : 1.0f);
            DrawTextStr(rt, selected.showBorder ? L"Borde: Sí" : L"Borde: No", lblFmt.Get(), borderToggle, selected.showBorder ? textMain.Get() : textSub.Get());
            hitRegions_.push_back({ borderToggle, HitKind::ToggleShowBorder, selected.id, 0 });
        } else if (isApp) {
            DrawTextStr(rt, L"EJECUCIÓN", secFmt.Get(), D2D1::RectF(opLeft, y, right, y + 18.0f), textSub.Get());
            DrawTextStr(rt, L"El destino del .lnk se guarda para no depender del archivo de acceso directo.", backFmt.Get(),
                D2D1::RectF(opLeft, y + 22.0f, right, y + 58.0f), textSub.Get());
        }
    }

    // Bottom actions
    const float btnY = h - 60.0f;
    const float btnH = 36.0f;
    float sx = left;
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = D2D1::RectF(sx, btnY, sx + 98.0f, btnY + btnH);
        const bool isHov = (hoveredKind_ == HitKind::SnapPreset && hoveredValue_ == static_cast<int>(kSnapOptions[i].preset));
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), border.Get(), 1.0f);
        DrawTextStr(rt, kSnapOptions[i].label, lblFmt.Get(), r, textSub.Get());
        hitRegions_.push_back({ r, HitKind::SnapPreset, selected.id, static_cast<int>(kSnapOptions[i].preset) });
        sx += 108.0f;
    }

    const D2D1_RECT_F rmRect = D2D1::RectF(right - 140.0f, btnY, right, btnY + btnH);
    const bool rmHov = (hoveredKind_ == HitKind::RemoveSelected);
    rt->FillRoundedRectangle(D2D1::RoundedRect(rmRect, 8.0f, 8.0f), dangerBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(rmRect, 8.0f, 8.0f), rmHov ? dangerText.Get() : border.Get(), rmHov ? 1.4f : 1.0f);
    DrawTextStr(rt, L"Quitar widget", lblFmt.Get(), rmRect, dangerText.Get());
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
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.132f, 0.162f, 0.225f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 1.0f), warn.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.12f, 0.15f, 1.0f), dangerBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.56f, 0.62f, 1.0f), dangerText.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f);
    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.0f);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 13.0f);
    auto valFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float padX = 30.0f;
    const float left = x0 + padX;
    const float right = x0 + w - padX;
    const float contentW = right - left;

    const ManagerDiagnostics diag = callbacks_.getDiagnostics ? callbacks_.getDiagnostics() : ManagerDiagnostics{};

    float y = 28.0f;
    DrawTextStr(rt, L"Settings", titleFmt.Get(), D2D1::RectF(left, y, right, y + 32.0f), textMain.Get());
    y += 50.0f;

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
    std::swprintf(cellBuf, 64, L"%d × %d px", diag.cellWidth, diag.cellHeight);
    wchar_t iconBuf[32]{};
    std::swprintf(iconBuf, 32, L"%d", diag.iconCount);
    wchar_t activeBuf[32]{};
    std::swprintf(activeBuf, 32, L"%zu", activeCount);

    drawRow(y + 10.0f,  L"Ventana host de iconos", diag.hostClass.empty() ? L"No detectada" : (L"SHELLDLL_DefView (" + diag.hostClass + L")"), textMain.Get());
    drawRow(y + 44.0f,  L"Espaciado de celda", cellBuf, textMain.Get());
    drawRow(y + 78.0f,  L"Iconos detectados en escritorio", iconBuf, textMain.Get());
    drawRow(y + 112.0f, L"Widgets activos", activeBuf, accent.Get());
    drawRow(y + 144.0f, L"Organizar iconos automáticamente", diag.autoArrangeEnabled ? L"Activo (bloquea reubicación)" : L"Desactivado", diag.autoArrangeEnabled ? warn.Get() : textMain.Get());

    y += 210.0f;

    // Actions card
    DrawTextStr(rt, L"ACCIONES", secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 24.0f;

    const float gap = 12.0f;
    const float bw = (contentW - gap) * 0.5f;
    const float bh = 42.0f;

    auto drawBtn = [&](float bx, float by, float width, const wchar_t* label, HitKind kind, bool dangerStyle) {
        const D2D1_RECT_F r = D2D1::RectF(bx, by, bx + width, by + bh);
        const bool isHov = (hoveredKind_ == kind);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), dangerStyle ? dangerBg.Get() : (isHov ? cardHov.Get() : cardBg.Get()));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), isHov ? (dangerStyle ? dangerText.Get() : accent.Get()) : border.Get(), isHov ? 1.4f : 1.0f);
        DrawTextStr(rt, label, btnFmt.Get(), r, dangerStyle ? dangerText.Get() : textMain.Get());
        hitRegions_.push_back({ r, kind, 0, 0 });
    };

    drawBtn(left, y, bw, L"Reubicar iconos colisionando", HitKind::ResolveCollisions, false);
    drawBtn(left + bw + gap, y, bw, L"Abrir carpeta de configuración", HitKind::OpenConfigFolder, false);
    y += bh + 12.0f;
    drawBtn(left, y, bw, L"Quitar todos los widgets", HitKind::RemoveAllWidgets, true);
    drawBtn(left + bw + gap, y, bw, L"Salir de VoidShell", HitKind::ExitApp, true);

    y += bh + 30.0f;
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
    case WM_SIZE:
        if (rt_) {
            rt_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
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
        if (wParam == kPreviewTimerId && IsVisible() &&
            (page_ == Page::Home || page_ == Page::EditWidget)) {
            Render();
        }
        return 0;

    case WM_MOUSEWHEEL: {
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
