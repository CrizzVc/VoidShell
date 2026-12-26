#include "ui/WidgetManagerWindow.hpp"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace voidshell {

namespace {

constexpr float kLogicalWidth = 880.0f;
constexpr float kLogicalHeight = 590.0f;
constexpr float kSidebarWidth = 256.0f;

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

constexpr SizePreset kSizePresets[] = {
    { 2, 2, L"2×2" },
    { 3, 2, L"3×2" },
    { 4, 2, L"4×2" }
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
        L"VoidShell — Gestor de widgets",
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

void WidgetManagerWindow::Show(std::uint32_t selectWidgetId) {
    if (hwnd_ == nullptr) {
        return;
    }
    if (selectWidgetId != 0) {
        selectedId_ = selectWidgetId;
    }
    Refresh(selectedId_);
    ::ShowWindow(hwnd_, SW_SHOW);
    ::SetForegroundWindow(hwnd_);
    ::SetTimer(hwnd_, kPreviewTimerId, 1000, nullptr);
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
            selectedId_ = widgets.empty() ? 0 : widgets.front().id;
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
    rt_.Reset();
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
    case HitKind::AddDefault:
        if (callbacks_.onAddWidget) {
            callbacks_.onAddWidget(ClockStyle::Minimal);
        }
        break;
    case HitKind::AddWithStyle:
        if (callbacks_.onAddWidget) {
            callbacks_.onAddWidget(static_cast<ClockStyle>(hit->value));
        }
        break;
    case HitKind::SelectWidget:
        selectedId_ = hit->id;
        Render();
        break;
    case HitKind::DeleteWidget:
    case HitKind::RemoveSelected:
        if (callbacks_.onRemoveWidget) {
            callbacks_.onRemoveWidget(hit->id);
        }
        break;
    case HitKind::StyleOption: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.style = static_cast<ClockStyle>(hit->value);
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
    case HitKind::OpacitySlider:
        ApplyOpacityAt(pt.x);
        break;
    case HitKind::SizeOption: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget && hit->value >= 0 && hit->value < 3) {
            cfg.gridCols = kSizePresets[hit->value].cols;
            cfg.gridRows = kSizePresets[hit->value].rows;
            callbacks_.onUpdateWidget(cfg, true);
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
    case HitKind::ToggleDate: {
        auto [ok, cfg] = findSelected();
        if (ok && callbacks_.onUpdateWidget) {
            cfg.showDate = !cfg.showDate;
            callbacks_.onUpdateWidget(cfg, false);
            Render();
        }
        break;
    }
    case HitKind::SnapPreset: {
        if (callbacks_.onSnapWidget) {
            callbacks_.onSnapWidget(selectedId_, static_cast<ClockSnapPreset>(hit->value));
        }
        Render();
        break;
    }
    default:
        break;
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
    if (selected == nullptr && !widgets.empty()) {
        selectedId_ = widgets.front().id;
        selected = &widgets.front();
    }

    const ClockTimeSnapshot time = ClockWidget::CaptureLocalTime(selected ? selected->use24Hour : true);

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0.055f, 0.067f, 0.090f, 1.0f)); // #0E1117

    DrawSidebar(rt_.Get(), kSidebarWidth, h, widgets, time);

    // Subtle divider between sidebar and main inspector
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> divBrush;
    rt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f), divBrush.GetAddressOf());
    rt_->DrawLine(D2D1::Point2F(kSidebarWidth, 0.0f), D2D1::Point2F(kSidebarWidth, h), divBrush.Get(), 1.0f);

    if (selected != nullptr) {
        DrawInspector(rt_.Get(), kSidebarWidth, w - kSidebarWidth, h, *selected, time);
    } else {
        DrawEmptyState(rt_.Get(), kSidebarWidth, w - kSidebarWidth, h, time);
    }

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseRenderTarget();
    }
}

void WidgetManagerWindow::DrawSidebar(
    ID2D1HwndRenderTarget* rt,
    float w,
    float h,
    const std::vector<ClockConfig>& widgets,
    const ClockTimeSnapshot& /*time*/
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sideBg, cardBg, cardHover, cardSel, border, accent, textMain, textSub, danger;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.075f, 0.094f, 0.137f, 1.0f), sideBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.105f, 0.130f, 0.185f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.135f, 0.165f, 0.230f, 1.0f), cardHover.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.145f, 0.195f, 0.295f, 1.0f), cardSel.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.65f, 0.98f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.44f, 0.52f, 1.0f), danger.GetAddressOf());

    rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, w, h), sideBg.Get());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 19.0f);
    auto subFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 11.5f);
    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f);
    auto itemFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
    auto btnFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto hintFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 10.5f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    DrawTextStr(rt, L"VoidShell", titleFmt.Get(), D2D1::RectF(20.0f, 18.0f, w - 20.0f, 44.0f), textMain.Get());
    DrawTextStr(rt, L"Widgets incrustados en escritorio", subFmt.Get(), D2D1::RectF(20.0f, 42.0f, w - 20.0f, 62.0f), textSub.Get());

    wchar_t header[64]{};
    std::swprintf(header, 64, L"ACTIVOS (%zu)", widgets.size());
    DrawTextStr(rt, header, secFmt.Get(), D2D1::RectF(20.0f, 76.0f, w - 20.0f, 94.0f), textSub.Get());

    float y = 100.0f;
    const float listBottom = h - 104.0f;

    if (widgets.empty()) {
        DrawTextStr(
            rt,
            L"No hay widgets en el escritorio.\nLa app sigue activa en la bandeja del sistema.",
            hintFmt.Get(),
            D2D1::RectF(22.0f, y + 36.0f, w - 22.0f, y + 120.0f),
            textSub.Get()
        );
    } else {
        for (const auto& item : widgets) {
            if (y + 56.0f > listBottom) {
                break;
            }
            const D2D1_RECT_F cardRect = D2D1::RectF(16.0f, y, w - 16.0f, y + 54.0f);
            const bool isSel = (item.id == selectedId_);
            const bool isHov = (hoveredKind_ == HitKind::SelectWidget && hoveredId_ == item.id);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> itemAccent;
            rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(item.accentRgb, 1.0f), itemAccent.GetAddressOf());

            const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(cardRect, 10.0f, 10.0f);
            rt->FillRoundedRectangle(rr, isSel ? cardSel.Get() : (isHov ? cardHover.Get() : cardBg.Get()));
            rt->DrawRoundedRectangle(rr, isSel ? accent.Get() : border.Get(), isSel ? 1.4f : 1.0f);

            // Color dot
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cardRect.left + 16.0f, cardRect.top + 27.0f), 5.0f, 5.0f), itemAccent.Get());

            wchar_t meta[64]{};
            std::swprintf(meta, 64, L"%s · %d×%d", ClockStyleName(item.style), item.gridCols, item.gridRows);
            DrawTextStr(rt, item.name, itemFmt.Get(), D2D1::RectF(cardRect.left + 30.0f, cardRect.top + 9.0f, cardRect.right - 34.0f, cardRect.top + 28.0f), textMain.Get());
            DrawTextStr(rt, meta, subFmt.Get(), D2D1::RectF(cardRect.left + 30.0f, cardRect.top + 28.0f, cardRect.right - 34.0f, cardRect.bottom - 8.0f), textSub.Get());

            hitRegions_.push_back({ cardRect, HitKind::SelectWidget, item.id, 0 });

            // Inline delete × button
            const D2D1_RECT_F delRect = D2D1::RectF(cardRect.right - 30.0f, cardRect.top + 13.0f, cardRect.right - 6.0f, cardRect.top + 41.0f);
            const bool delHov = (hoveredKind_ == HitKind::DeleteWidget && hoveredId_ == item.id);
            DrawTextStr(rt, L"×", itemFmt.Get(), delRect, delHov ? danger.Get() : textSub.Get());
            hitRegions_.push_back({ delRect, HitKind::DeleteWidget, item.id, 0 });

            y += 62.0f;
        }
    }

    // "+ Agregar reloj" button
    const D2D1_RECT_F addRect = D2D1::RectF(16.0f, h - 92.0f, w - 16.0f, h - 54.0f);
    const bool addHov = (hoveredKind_ == HitKind::AddDefault);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> addBrush;
    rt->CreateSolidColorBrush(
        addHov ? D2D1::ColorF(0.45f, 0.71f, 1.0f, 1.0f) : D2D1::ColorF(0.32f, 0.58f, 0.94f, 1.0f),
        addBrush.GetAddressOf()
    );
    rt->FillRoundedRectangle(D2D1::RoundedRect(addRect, 9.0f, 9.0f), addBrush.Get());
    DrawTextStr(rt, L"+  Agregar reloj", btnFmt.Get(), addRect, textMain.Get());
    hitRegions_.push_back({ addRect, HitKind::AddDefault, 0, 0 });

    DrawTextStr(
        rt,
        L"Al cerrar esta ventana, la app sigue en iconos ocultos.",
        hintFmt.Get(),
        D2D1::RectF(16.0f, h - 46.0f, w - 16.0f, h - 10.0f),
        textSub.Get()
    );
}

void WidgetManagerWindow::DrawInspector(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const ClockConfig& selected,
    const ClockTimeSnapshot& time
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stageBg, dotBrush, cardBg, cardHov, border, accent, textMain, textSub, dangerBg, dangerText;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.045f, 0.055f, 0.075f, 1.0f), stageBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.045f), dotBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.130f, 0.160f, 0.220f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f), border.GetAddressOf());
    rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(selected.accentRgb, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.12f, 0.15f, 1.0f), dangerBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.56f, 0.62f, 1.0f), dangerText.GetAddressOf());

    const float pad = 26.0f;
    const float left = x0 + pad;
    const float right = x0 + w - pad;
    const float contentW = right - left;

    auto secFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.0f);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto valFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0f);

    // Header
    wchar_t heading[128]{};
    std::swprintf(heading, 128, L"%s  ·  %s", selected.name.c_str(), ClockStyleName(selected.style));
    DrawTextStr(rt, heading, titleFmt.Get(), D2D1::RectF(left, 16.0f, right, 44.0f), textMain.Get());

    // Live preview stage
    const D2D1_RECT_F stageRect = D2D1::RectF(left, 50.0f, right, 224.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), stageBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(stageRect, 14.0f, 14.0f), border.Get(), 1.0f);

    // Subtle desktop grid dots inside stage
    for (float gx = stageRect.left + 22.0f; gx < stageRect.right - 10.0f; gx += 26.0f) {
        for (float gy = stageRect.top + 20.0f; gy < stageRect.bottom - 10.0f; gy += 26.0f) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), 1.0f, 1.0f), dotBrush.Get());
        }
    }

    // Actual widget aspect ratio preview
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

    ClockWidget::DrawClockCard(
        rt,
        dwriteFactory_,
        D2D1::RectF(stageCX - prevW * 0.5f, stageCY - prevH * 0.5f, stageCX + prevW * 0.5f, stageCY + prevH * 0.5f),
        selected,
        time,
        false,
        false,
        false
    );

    // 1. Style selector (4 visual mini cards)
    float y = 238.0f;
    DrawTextStr(rt, L"ESTILO DE DISEÑO", secFmt.Get(), D2D1::RectF(left, y, right, y + 18.0f), textSub.Get());
    y += 22.0f;

    const float gap = 12.0f;
    const float styleCardW = (contentW - gap * 3.0f) / 4.0f;
    const float styleCardH = 98.0f;
    for (int i = 0; i < 4; ++i) {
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
            D2D1::RectF(sRect.left + 14.0f, sRect.top + 8.0f, sRect.right - 14.0f, sRect.bottom - 24.0f),
            thumbCfg,
            time,
            false,
            false,
            false
        );

        DrawTextStr(rt, ClockStyleName(style), lblFmt.Get(), D2D1::RectF(sRect.left, sRect.bottom - 24.0f, sRect.right, sRect.bottom - 4.0f), isActive ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ sRect, HitKind::StyleOption, selected.id, i });
    }

    // 2. Color swatches + Opacity row
    y += styleCardH + 18.0f;
    const float halfW = (contentW - 24.0f) * 0.5f;

    DrawTextStr(rt, L"COLOR DE ACENTO", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
    for (int i = 0; i < kAccentPaletteCount; ++i) {
        const float cx = left + 16.0f + i * 38.0f;
        const float cy = y + 38.0f;
        const bool isActive = ((selected.accentRgb & 0xFFFFFFu) == (kAccentPalette[i].rgb & 0xFFFFFFu));
        const bool isHov = (hoveredKind_ == HitKind::AccentSwatch && hoveredValue_ == i);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> swBrush;
        rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(kAccentPalette[i].rgb, 1.0f), swBrush.GetAddressOf());
        if (isActive || isHov) {
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 14.5f, 14.5f), textMain.Get(), isActive ? 2.0f : 1.0f);
        }
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.5f, 10.5f), swBrush.Get());
        hitRegions_.push_back({ D2D1::RectF(cx - 16.0f, cy - 16.0f, cx + 16.0f, cy + 16.0f), HitKind::AccentSwatch, selected.id, i });
    }

    const float opLeft = left + halfW + 24.0f;
    DrawTextStr(rt, L"OPACIDAD", secFmt.Get(), D2D1::RectF(opLeft, y, right - 44.0f, y + 18.0f), textSub.Get());
    wchar_t opText[16]{};
    std::swprintf(opText, 16, L"%d%%", static_cast<int>(selected.opacity * 100.0f + 0.5f));
    DrawTextStr(rt, opText, valFmt.Get(), D2D1::RectF(right - 48.0f, y, right, y + 18.0f), textMain.Get());

    opacityTrackRect_ = D2D1::RectF(opLeft, y + 35.0f, right, y + 41.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), trackBrush.GetAddressOf());
    rt->FillRoundedRectangle(D2D1::RoundedRect(opacityTrackRect_, 3.0f, 3.0f), trackBrush.Get());

    const float opFrac = std::clamp((selected.opacity - 0.25f) / (0.96f - 0.25f), 0.0f, 1.0f);
    const float knobX = opacityTrackRect_.left + (opacityTrackRect_.right - opacityTrackRect_.left) * opFrac;
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(opacityTrackRect_.left, opacityTrackRect_.top, knobX, opacityTrackRect_.bottom), 3.0f, 3.0f), accent.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, (opacityTrackRect_.top + opacityTrackRect_.bottom) * 0.5f), 7.5f, 7.5f), textMain.Get());
    hitRegions_.push_back({ D2D1::RectF(opacityTrackRect_.left - 6.0f, opacityTrackRect_.top - 12.0f, opacityTrackRect_.right + 6.0f, opacityTrackRect_.bottom + 12.0f), HitKind::OpacitySlider, selected.id, 0 });

    // 3. Size + Toggles row
    y += 66.0f;
    DrawTextStr(rt, L"TAMAÑO EN CUADRÍCULA", secFmt.Get(), D2D1::RectF(left, y, left + halfW, y + 18.0f), textSub.Get());
    const float pillGap = 8.0f;
    const float szW = (halfW - pillGap * 2.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = D2D1::RectF(left + i * (szW + pillGap), y + 24.0f, left + i * (szW + pillGap) + szW, y + 54.0f);
        const bool isActive = (selected.gridCols == kSizePresets[i].cols && selected.gridRows == kSizePresets[i].rows);
        const bool isHov = (hoveredKind_ == HitKind::SizeOption && hoveredValue_ == i);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isActive ? accent.Get() : border.Get(), isActive ? 1.5f : 1.0f);
        DrawTextStr(rt, kSizePresets[i].label, lblFmt.Get(), r, isActive ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ r, HitKind::SizeOption, selected.id, i });
    }

    DrawTextStr(rt, L"OPCIONES", secFmt.Get(), D2D1::RectF(opLeft, y, right, y + 18.0f), textSub.Get());
    struct ToggleItem {
        HitKind kind;
        const wchar_t* label;
        bool on;
    };
    const ToggleItem toggles[3] = {
        { HitKind::Toggle24Hour,  L"24 h",     selected.use24Hour },
        { HitKind::ToggleSeconds, L"Segundos", selected.showSeconds },
        { HitKind::ToggleDate,    L"Fecha",    selected.showDate }
    };
    const float tgW = (halfW - pillGap * 2.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = D2D1::RectF(opLeft + i * (tgW + pillGap), y + 24.0f, opLeft + i * (tgW + pillGap) + tgW, y + 54.0f);
        const bool isHov = (hoveredKind_ == toggles[i].kind);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), toggles[i].on ? accent.Get() : border.Get(), toggles[i].on ? 1.5f : 1.0f);
        DrawTextStr(rt, toggles[i].label, lblFmt.Get(), r, toggles[i].on ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ r, toggles[i].kind, selected.id, 0 });
    }

    // 4. Bottom actions: snap presets + remove widget
    const float btnY = h - 58.0f;
    const float btnH = 34.0f;
    float sx = left;
    for (int i = 0; i < 3; ++i) {
        const D2D1_RECT_F r = D2D1::RectF(sx, btnY, sx + 94.0f, btnY + btnH);
        const bool isHov = (hoveredKind_ == HitKind::SnapPreset && hoveredValue_ == static_cast<int>(kSnapOptions[i].preset));
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), border.Get(), 1.0f);
        DrawTextStr(rt, kSnapOptions[i].label, lblFmt.Get(), r, textSub.Get());
        hitRegions_.push_back({ r, HitKind::SnapPreset, selected.id, static_cast<int>(kSnapOptions[i].preset) });
        sx += 102.0f;
    }

    const D2D1_RECT_F rmRect = D2D1::RectF(right - 134.0f, btnY, right, btnY + btnH);
    const bool rmHov = (hoveredKind_ == HitKind::RemoveSelected);
    rt->FillRoundedRectangle(D2D1::RoundedRect(rmRect, 8.0f, 8.0f), dangerBg.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(rmRect, 8.0f, 8.0f), rmHov ? dangerText.Get() : border.Get(), rmHov ? 1.4f : 1.0f);
    DrawTextStr(rt, L"Quitar widget", lblFmt.Get(), rmRect, dangerText.Get());
    hitRegions_.push_back({ rmRect, HitKind::RemoveSelected, selected.id, 0 });
}

void WidgetManagerWindow::DrawEmptyState(
    ID2D1HwndRenderTarget* rt,
    float x0,
    float w,
    float h,
    const ClockTimeSnapshot& time
) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> cardBg, cardHov, border, accent, textMain, textSub;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.095f, 0.118f, 0.165f, 1.0f), cardBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.135f, 0.168f, 0.235f, 1.0f), cardHov.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f), border.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.65f, 0.98f, 1.0f), accent.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.68f, 0.78f, 1.0f), textSub.GetAddressOf());

    auto titleFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 22.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto subFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, 13.0f, DWRITE_TEXT_ALIGNMENT_CENTER);
    auto lblFmt = MakeTextFmt(dwriteFactory_, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, DWRITE_TEXT_ALIGNMENT_CENTER);

    const float pad = 34.0f;
    const float left = x0 + pad;
    const float right = x0 + w - pad;
    const float contentW = right - left;

    DrawTextStr(rt, L"Elige un estilo de reloj para agregar", titleFmt.Get(), D2D1::RectF(left, h * 0.16f, right, h * 0.16f + 36.0f), textMain.Get());
    DrawTextStr(rt, L"Haz click en cualquier diseño y se incrustará en la cuadrícula del escritorio.", subFmt.Get(), D2D1::RectF(left, h * 0.16f + 36.0f, right, h * 0.16f + 62.0f), textSub.Get());

    const float gap = 14.0f;
    const float cardW = (contentW - gap) * 0.5f;
    const float cardH = 152.0f;
    const float topY = h * 0.34f;

    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        const D2D1_RECT_F r = D2D1::RectF(
            left + col * (cardW + gap),
            topY + row * (cardH + gap),
            left + col * (cardW + gap) + cardW,
            topY + row * (cardH + gap) + cardH
        );
        const bool isHov = (hoveredKind_ == HitKind::AddWithStyle && hoveredValue_ == i);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, 12.0f, 12.0f), isHov ? cardHov.Get() : cardBg.Get());
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 12.0f, 12.0f), isHov ? accent.Get() : border.Get(), isHov ? 1.6f : 1.0f);

        ClockConfig previewCfg{};
        previewCfg.style = static_cast<ClockStyle>(i);
        previewCfg.accentRgb = kAccentPalette[i].rgb;
        previewCfg.opacity = 0.85f;
        ClockWidget::DrawClockCard(
            rt,
            dwriteFactory_,
            D2D1::RectF(r.left + 44.0f, r.top + 14.0f, r.right - 44.0f, r.bottom - 34.0f),
            previewCfg,
            time,
            false,
            false,
            false
        );

        std::wstring label = std::wstring(L"+  ") + ClockStyleName(previewCfg.style);
        DrawTextStr(rt, label, lblFmt.Get(), D2D1::RectF(r.left, r.bottom - 30.0f, r.right, r.bottom - 8.0f), isHov ? textMain.Get() : textSub.Get());
        hitRegions_.push_back({ r, HitKind::AddWithStyle, 0, i });
    }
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
        if (wParam == kPreviewTimerId && IsVisible()) {
            Render();
        }
        return 0;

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
        } else {
            HandleClick(pt);
        }
        return 0;
    }

    case WM_LBUTTONUP:
        if (draggingOpacity_) {
            draggingOpacity_ = false;
            if (::GetCapture() == hwnd_) {
                ::ReleaseCapture();
            }
        }
        return 0;

    case WM_CAPTURECHANGED:
        draggingOpacity_ = false;
        return 0;

    case WM_CLOSE:
        // Closing the manager hides it instead of exiting VoidShell; the tray icon keeps running.
        Hide();
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace voidshell
