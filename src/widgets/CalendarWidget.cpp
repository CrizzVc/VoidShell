#include "widgets/CalendarWidget.hpp"

#include <algorithm>
#include <cwctype>

namespace voidshell {

namespace {

enum MenuCommandId : UINT {
    kCmdEditInManager = 1,
    kCmdToggleBackground = 10,
    kCmdForceResolve = 20,
    kCmdSnapTopRight = 30,
    kCmdSnapTopLeft = 31,
    kCmdSnapBottomRight = 32,
    kCmdRemoveWidget = 40,
    kCmdExit = 50
};

Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeFormat(
    IDWriteFactory* dwrite,
    float size,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_CENTER
) {
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    if (dwrite && SUCCEEDED(dwrite->CreateTextFormat(
            L"Segoe UI Variable Display", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"", fmt.GetAddressOf()))) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return fmt;
}

void DrawText(
    ID2D1RenderTarget* rt,
    const std::wstring& text,
    IDWriteTextFormat* format,
    const D2D1_RECT_F& rect,
    ID2D1Brush* brush
) {
    if (rt && format && brush && !text.empty()) {
        rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), format, rect, brush);
    }
}

int DaysInMonth(int year, int month) noexcept {
    constexpr int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const bool leapYear = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leapYear ? 29 : days[month - 1];
}

std::wstring FormatDate(const SYSTEMTIME& date, const wchar_t* format) {
    wchar_t buffer[96]{};
    if (::GetDateFormatEx(
            LOCALE_NAME_USER_DEFAULT, 0, &date, format,
            buffer, static_cast<int>(sizeof(buffer) / sizeof(buffer[0])), nullptr) > 0) {
        return buffer;
    }
    return {};
}

D2D1_COLOR_F DerivedFontColor(std::uint32_t rgb, float brightness, float alpha) noexcept {
    D2D1_COLOR_F color = ClockWidget::RgbToColorF(rgb, alpha);
    color.r *= brightness;
    color.g *= brightness;
    color.b *= brightness;
    return color;
}

} // namespace

CalendarWidget::CalendarWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config)
    : LayeredWidget(d2dFactory, dwriteFactory), config_(std::move(config)) {}

void CalendarWidget::DrawCalendarCard(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    bool hovered,
    bool dragging,
    bool autoArrangeWarning,
    int monthOffset
) {
    if (!rt || !dwriteFactory) {
        return;
    }

    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    if (width <= 24.0f || height <= 24.0f) {
        return;
    }

    const float minDim = std::min(width, height);
    const float inset = std::clamp(minDim * 0.035f, 3.0f, 8.0f);
    const D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
        D2D1::RectF(bounds.left + inset, bounds.top + inset, bounds.right - inset, bounds.bottom - inset),
        std::clamp(minDim * 0.07f, 8.0f, 20.0f),
        std::clamp(minDim * 0.07f, 8.0f, 20.0f)
    );

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backgroundBrush, borderBrush, textBrush, mutedBrush, fadedBrush, todayBrush, todayTextBrush, warningBrush;
    const D2D1_COLOR_F bg = ClockWidget::RgbToColorF(config.backgroundRgb, std::clamp(config.opacity, 0.25f, 0.96f));
    const auto textRgb=config.showBackground ? ReadableText(config.calendarFontRgb,config.backgroundRgb) : config.calendarFontRgb;
    const D2D1_COLOR_F fontColor = ClockWidget::RgbToColorF(textRgb, 0.97f);
    const float fontBrightness = 0.299f * fontColor.r + 0.587f * fontColor.g + 0.114f * fontColor.b;
    rt->CreateSolidColorBrush(bg, backgroundBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.82f, 0.87f, 0.98f, hovered || dragging ? 0.48f : 0.22f), borderBrush.GetAddressOf());
    rt->CreateSolidColorBrush(fontColor, textBrush.GetAddressOf());
    rt->CreateSolidColorBrush(DerivedFontColor(textRgb, 0.68f, 0.94f), mutedBrush.GetAddressOf());
    rt->CreateSolidColorBrush(DerivedFontColor(textRgb, 0.46f, 0.82f), fadedBrush.GetAddressOf());
    rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(textRgb, 0.98f), todayBrush.GetAddressOf());
    rt->CreateSolidColorBrush(
        fontBrightness > 0.52f ? D2D1::ColorF(0.08f, 0.10f, 0.16f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f),
        todayTextBrush.GetAddressOf()
    );
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.95f), warningBrush.GetAddressOf());

    if (config.showBackground) {
        rt->FillRoundedRectangle(card, backgroundBrush.Get());
    }
    if (config.showBorder) {
        rt->DrawRoundedRectangle(card, borderBrush.Get(), dragging ? 1.5f : 1.0f);
    }

    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    int year = now.wYear;
    int month = now.wMonth;
    int remainingOffset = std::clamp(monthOffset, -1200, 1200);
    while (remainingOffset < 0) {
        if (--month == 0) {
            month = 12;
            --year;
        }
        ++remainingOffset;
    }
    while (remainingOffset > 0) {
        if (++month == 13) {
            month = 1;
            ++year;
        }
        --remainingOffset;
    }

    SYSTEMTIME firstDay{};
    firstDay.wYear = static_cast<WORD>(year);
    firstDay.wMonth = static_cast<WORD>(month);
    firstDay.wDay = 1;
    FILETIME firstDayFileTime{};
    SYSTEMTIME firstDayUtc{};
    if (!::SystemTimeToFileTime(&firstDay, &firstDayFileTime) ||
        !::FileTimeToSystemTime(&firstDayFileTime, &firstDayUtc)) {
        return;
    }

    const int firstWeekday = (static_cast<int>(firstDayUtc.wDayOfWeek) + 6) % 7;
    const int daysThisMonth = DaysInMonth(year, month);
    const int daysLastMonth = DaysInMonth(month == 1 ? year - 1 : year, month == 1 ? 12 : month - 1);
    const int rowCount = std::clamp((firstWeekday + daysThisMonth + 6) / 7, 5, 6);

    const float cardW = card.rect.right - card.rect.left;
    const float cardH = card.rect.bottom - card.rect.top;
    const float padX = std::clamp(cardW * 0.055f, 4.0f, 20.0f);
    const float headerH = cardH * 0.22f;
    const float weekdayH = cardH * 0.12f;
    const float gridTop = card.rect.top + headerH + weekdayH;
    const float gridH = std::max(1.0f, card.rect.bottom - gridTop - cardH * 0.055f);
    const float gridW = std::max(1.0f, cardW - padX * 2.0f);
    const float cellW = gridW / 7.0f;
    const float cellH = gridH / static_cast<float>(rowCount);

    std::wstring monthTitle = FormatDate(firstDay, L"MMMM yyyy");
    if (monthTitle.empty()) {
        wchar_t fallback[32]{};
        std::swprintf(fallback, 32, L"%02d / %d", month, year);
        monthTitle = fallback;
    }
    std::transform(monthTitle.begin(), monthTitle.end(), monthTitle.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towupper(ch));
    });

    const bool compactPreview = cardW < 155.0f;
    const float titleSize = std::clamp(std::min(cardW * 0.058f, headerH * 0.44f), 6.0f, 26.0f);
    auto titleFormat = MakeFormat(dwriteFactory, titleSize, DWRITE_FONT_WEIGHT_BOLD);
    auto arrowFormat = MakeFormat(dwriteFactory, std::clamp(titleSize * 1.35f, 8.0f, 32.0f), DWRITE_FONT_WEIGHT_REGULAR);
    const float arrowPad = compactPreview ? 10.0f : 24.0f;
    DrawText(rt, monthTitle, titleFormat.Get(),
        D2D1::RectF(card.rect.left + padX + arrowPad, card.rect.top, card.rect.right - padX - arrowPad, card.rect.top + headerH),
        textBrush.Get());
    if (!compactPreview) {
        DrawText(rt, L"‹", arrowFormat.Get(),
            D2D1::RectF(card.rect.left + padX * 0.2f, card.rect.top, card.rect.left + padX + 18.0f, card.rect.top + headerH),
            textBrush.Get());
        DrawText(rt, L"›", arrowFormat.Get(),
            D2D1::RectF(card.rect.right - padX - 18.0f, card.rect.top, card.rect.right - padX * 0.2f, card.rect.top + headerH),
            textBrush.Get());
    }

    SYSTEMTIME weekdayDate{};
    weekdayDate.wYear = 2024;
    weekdayDate.wMonth = 1;
    auto weekdayFormat = MakeFormat(dwriteFactory, std::clamp(std::min(cellW * 0.36f, weekdayH * 0.56f), 4.5f, 15.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    for (int col = 0; col < 7; ++col) {
        weekdayDate.wDay = static_cast<WORD>(col + 1);
        std::wstring weekday = FormatDate(weekdayDate, L"ddd");
        if (weekday.empty()) {
            constexpr const wchar_t* fallbackDays[] = { L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat", L"Sun" };
            weekday = fallbackDays[col];
        }
        if (compactPreview && weekday.size() > 1) {
            weekday.resize(1);
        }
        DrawText(rt, weekday, weekdayFormat.Get(),
            D2D1::RectF(card.rect.left + padX + col * cellW, card.rect.top + headerH, card.rect.left + padX + (col + 1) * cellW, gridTop),
            mutedBrush.Get());
    }

    auto dayFormat = MakeFormat(dwriteFactory, std::clamp(std::min(cellW * 0.44f, cellH * 0.48f), 4.8f, 22.0f), DWRITE_FONT_WEIGHT_MEDIUM);
    for (int index = 0; index < rowCount * 7; ++index) {
        int day = index - firstWeekday + 1;
        bool inCurrentMonth = true;
        if (day < 1) {
            day += daysLastMonth;
            inCurrentMonth = false;
        } else if (day > daysThisMonth) {
            day -= daysThisMonth;
            inCurrentMonth = false;
        }

        const int row = index / 7;
        const int col = index % 7;
        const float cx = card.rect.left + padX + (static_cast<float>(col) + 0.5f) * cellW;
        const float cy = gridTop + (static_cast<float>(row) + 0.5f) * cellH;
        const float radius = std::min(cellW, cellH) * 0.36f;
        const bool isToday = inCurrentMonth && monthOffset == 0 && day == now.wDay;

        if (isToday) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), todayBrush.Get());
        }

        wchar_t dayText[4]{};
        std::swprintf(dayText, 4, L"%d", day);
        DrawText(rt, dayText, dayFormat.Get(),
            D2D1::RectF(cx - cellW * 0.5f, cy - cellH * 0.5f, cx + cellW * 0.5f, cy + cellH * 0.5f),
            isToday ? todayTextBrush.Get() : (inCurrentMonth ? textBrush.Get() : fadedBrush.Get()));
    }

    if (autoArrangeWarning) {
        rt->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(card.rect.right - padX * 0.5f, card.rect.bottom - padX * 0.5f), 3.5f, 3.5f),
            warningBrush.Get()
        );
    }
}

void CalendarWidget::StartCalendarTimer() const noexcept {
    if (hwnd()) {
        ::SetTimer(hwnd(), kCalendarTimerId, 60000, nullptr);
    }
}

void CalendarWidget::StopCalendarTimer() const noexcept {
    if (hwnd()) {
        ::KillTimer(hwnd(), kCalendarTimerId);
    }
}

void CalendarWidget::SetConfig(const ClockConfig& next, bool redraw) {
    config_ = next;
    if (redraw) {
        Render();
    }
}

void CalendarWidget::SetStatusInfo(ClockStatusInfo info) {
    const bool warningChanged = status_.autoArrangeEnabled != info.autoArrangeEnabled;
    status_ = std::move(info);
    if (warningChanged) {
        Render();
    }
}

void CalendarWidget::OnWindowCreated() {
    StartCalendarTimer();
}

void CalendarWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    DrawCalendarCard(
        rt,
        dwriteFactory(),
        D2D1::RectF(0.0f, 0.0f, width, height),
        config_,
        isHovered(),
        isDragging(),
        status_.autoArrangeEnabled,
        monthOffset_
    );
}

void CalendarWidget::OnClick(POINT clientPt) {
    if (clientPt.y > height() * 0.28f) {
        return;
    }
    if (clientPt.x < width() * 0.24f && monthOffset_ > -1200) {
        --monthOffset_;
    } else if (clientPt.x > width() * 0.76f && monthOffset_ < 1200) {
        ++monthOffset_;
    } else {
        return;
    }
    Render();
}

void CalendarWidget::OnTimer(UINT_PTR timerId) {
    if (timerId == kCalendarTimerId) {
        Render();
    }
}

void CalendarWidget::NotifyConfigChanged() {
    if (onConfigChanged_) {
        onConfigChanged_(config_);
    }
}

void CalendarWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (!menu) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar widget…");
    ::AppendMenuW(menu, MF_STRING | (config_.showBackground ? MF_CHECKED : 0), kCmdToggleBackground, L"Mostrar fondo");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU positionMenu = ::CreatePopupMenu();
    ::AppendMenuW(positionMenu, MF_STRING, kCmdSnapTopRight, L"Superior derecha");
    ::AppendMenuW(positionMenu, MF_STRING, kCmdSnapTopLeft, L"Superior izquierda");
    ::AppendMenuW(positionMenu, MF_STRING, kCmdSnapBottomRight, L"Inferior derecha");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(positionMenu), L"Ajustar posición");
    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Haz clic en ‹ y › para cambiar de mes");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdRemoveWidget, L"Quitar este widget");
    ::AppendMenuW(menu, MF_STRING, kCmdExit, L"Salir de VoidShell");

    ::SetForegroundWindow(hwnd());
    const UINT command = ::TrackPopupMenu(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        screenPt.x,
        screenPt.y,
        0,
        hwnd(),
        nullptr
    );
    ::PostMessageW(hwnd(), WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    switch (command) {
    case kCmdEditInManager:
        if (onEdit_) onEdit_();
        break;
    case kCmdToggleBackground:
        config_.showBackground = !config_.showBackground;
        Render();
        NotifyConfigChanged();
        break;
    case kCmdForceResolve:
        if (onForceResolve_) onForceResolve_();
        break;
    case kCmdSnapTopRight:
        if (onPreset_) onPreset_(ClockSnapPreset::TopRight);
        break;
    case kCmdSnapTopLeft:
        if (onPreset_) onPreset_(ClockSnapPreset::TopLeft);
        break;
    case kCmdSnapBottomRight:
        if (onPreset_) onPreset_(ClockSnapPreset::BottomRight);
        break;
    case kCmdRemoveWidget:
        if (onRemove_) onRemove_();
        break;
    case kCmdExit:
        if (onExit_) onExit_();
        break;
    default:
        break;
    }
}

} // namespace voidshell
