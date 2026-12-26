#include "widgets/ClockWidget.hpp"

#include <algorithm>
#include <cstdio>

namespace voidshell {

namespace {

enum MenuCommandId : UINT {
    kCmdToggleFormat = 1,
    kCmdForceResolve = 2,
    kCmdSnapTopRight = 3,
    kCmdSnapTopLeft = 4,
    kCmdSnapBottomRight = 5,
    kCmdExit = 6
};

} // namespace

ClockWidget::ClockWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory)
    : LayeredWidget(d2dFactory, dwriteFactory) {
    UpdateTimeStrings();
}

void ClockWidget::StartClockTimer() const noexcept {
    if (hwnd() != nullptr) {
        ::SetTimer(hwnd(), kClockTimerId, 1000, nullptr);
    }
}

void ClockWidget::StopClockTimer() const noexcept {
    if (hwnd() != nullptr) {
        ::KillTimer(hwnd(), kClockTimerId);
    }
}

void ClockWidget::SetUse24Hour(bool use24) {
    if (use24Hour_ != use24) {
        use24Hour_ = use24;
        UpdateTimeStrings();
        Render();
    }
}

void ClockWidget::SetStatusInfo(ClockStatusInfo info) {
    const bool warnChanged = (status_.autoArrangeEnabled != info.autoArrangeEnabled);
    status_ = std::move(info);
    if (warnChanged) {
        Render();
    }
}

void ClockWidget::OnDeviceResourcesCreated(ID2D1DCRenderTarget* rt) {
    rt->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.08f, 0.12f, 0.72f), bgBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f), borderBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.97f, 0.99f, 0.96f), textPrimaryBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.80f, 0.88f, 0.78f), textSecondaryBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.92f), accentBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), trackBrush_.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.92f), warnBrush_.ReleaseAndGetAddressOf());
}

void ClockWidget::OnDeviceResourcesDiscarded() {
    bgBrush_.Reset();
    borderBrush_.Reset();
    textPrimaryBrush_.Reset();
    textSecondaryBrush_.Reset();
    accentBrush_.Reset();
    trackBrush_.Reset();
    warnBrush_.Reset();
}

void ClockWidget::EnsureTextFormats(float width, float height) {
    if (dwriteFactory() == nullptr) {
        return;
    }
    if (timeFormat_ && cachedFormatWidth_ == width && cachedFormatHeight_ == height) {
        return;
    }

    cachedFormatWidth_ = width;
    cachedFormatHeight_ = height;

    const float base = std::min(width, height);
    const float timeSize = std::clamp(std::min(width * 0.24f, height * 0.26f), 22.0f, 72.0f);
    const float smallSize = std::clamp(base * 0.085f, 10.0f, 20.0f);
    const float dateSize = std::clamp(std::min(width * 0.095f, height * 0.09f), 10.0f, 22.0f);
    const float badgeSize = std::clamp(base * 0.062f, 8.5f, 13.0f);

    if (SUCCEEDED(dwriteFactory()->CreateTextFormat(
            L"Segoe UI Variable Display",
            nullptr,
            DWRITE_FONT_WEIGHT_LIGHT,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            timeSize,
            L"",
            timeFormat_.ReleaseAndGetAddressOf()))) {
        timeFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        timeFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        timeFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(dwriteFactory()->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_MEDIUM,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            smallSize,
            L"",
            smallFormat_.ReleaseAndGetAddressOf()))) {
        smallFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        smallFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }

    if (SUCCEEDED(dwriteFactory()->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            dateSize,
            L"",
            dateFormat_.ReleaseAndGetAddressOf()))) {
        dateFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        dateFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        dateFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(dwriteFactory()->CreateTextFormat(
            L"Segoe UI",
            nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            badgeSize,
            L"",
            badgeFormat_.ReleaseAndGetAddressOf()))) {
        badgeFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        badgeFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }
}

void ClockWidget::UpdateTimeStrings() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    currentSecond_ = st.wSecond;

    wchar_t timeBuf[32]{};
    if (use24Hour_) {
        std::swprintf(timeBuf, sizeof(timeBuf) / sizeof(wchar_t), L"%02d:%02d", st.wHour, st.wMinute);
        amPmText_.clear();
    } else {
        int hour12 = st.wHour % 12;
        if (hour12 == 0) {
            hour12 = 12;
        }
        std::swprintf(timeBuf, sizeof(timeBuf) / sizeof(wchar_t), L"%d:%02d", hour12, st.wMinute);
        amPmText_ = (st.wHour >= 12) ? L"PM" : L"AM";
    }
    timeText_ = timeBuf;

    wchar_t secBuf[16]{};
    std::swprintf(secBuf, sizeof(secBuf) / sizeof(wchar_t), L"%02d", st.wSecond);
    secondsText_ = secBuf;

    wchar_t dateBuf[64]{};
    if (::GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"ddd, d MMM", dateBuf, 64, nullptr) > 0) {
        dateText_ = dateBuf;
    } else {
        std::swprintf(dateBuf, sizeof(dateBuf) / sizeof(wchar_t), L"%02d/%02d/%04d", st.wDay, st.wMonth, st.wYear);
        dateText_ = dateBuf;
    }
}

void ClockWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    if (!bgBrush_) {
        return;
    }

    EnsureTextFormats(width, height);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const float pad = std::clamp(std::min(width, height) * 0.045f, 5.0f, 10.0f);
    const float radius = std::clamp(std::min(width, height) * 0.11f, 12.0f, 22.0f);

    const D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
        D2D1::RectF(pad, pad, width - pad, height - pad),
        radius,
        radius
    );

    // Subtle lift when hovered or dragged.
    if (isDragging()) {
        bgBrush_->SetColor(D2D1::ColorF(0.08f, 0.11f, 0.17f, 0.86f));
        borderBrush_->SetColor(D2D1::ColorF(0.38f, 0.65f, 0.98f, 0.68f));
    } else if (isHovered()) {
        bgBrush_->SetColor(D2D1::ColorF(0.07f, 0.09f, 0.14f, 0.80f));
        borderBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f));
    } else {
        bgBrush_->SetColor(D2D1::ColorF(0.06f, 0.08f, 0.12f, 0.68f));
        borderBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
    }

    rt->FillRoundedRectangle(card, bgBrush_.Get());
    rt->DrawRoundedRectangle(card, borderBrush_.Get(), isDragging() ? 1.5f : 1.0f);

    const float innerLeft = card.rect.left + pad * 2.0f;
    const float innerRight = card.rect.right - pad * 2.0f;
    const float innerTop = card.rect.top + pad * 1.8f;
    const float innerBottom = card.rect.bottom - pad * 1.8f;
    const float innerHeight = innerBottom - innerTop;

    // Top row: subtle label on left + seconds on right
    if (badgeFormat_) {
        const wchar_t* label = use24Hour_ ? L"VOID" : amPmText_.c_str();
        D2D1_RECT_F badgeRect = D2D1::RectF(innerLeft, innerTop, innerRight, innerTop + innerHeight * 0.20f);
        rt->DrawText(
            label,
            static_cast<UINT32>(::lstrlenW(label)),
            badgeFormat_.Get(),
            badgeRect,
            textSecondaryBrush_.Get()
        );
    }

    if (smallFormat_) {
        D2D1_RECT_F secRect = D2D1::RectF(innerLeft, innerTop - 1.0f, innerRight, innerTop + innerHeight * 0.22f);
        rt->DrawText(
            secondsText_.c_str(),
            static_cast<UINT32>(secondsText_.size()),
            smallFormat_.Get(),
            secRect,
            accentBrush_.Get()
        );
    }

    // Center: main time
    if (timeFormat_) {
        D2D1_RECT_F timeRect = D2D1::RectF(
            card.rect.left + 4.0f,
            innerTop + innerHeight * 0.14f,
            card.rect.right - 4.0f,
            innerTop + innerHeight * 0.64f
        );
        rt->DrawText(
            timeText_.c_str(),
            static_cast<UINT32>(timeText_.size()),
            timeFormat_.Get(),
            timeRect,
            textPrimaryBrush_.Get()
        );
    }

    // Seconds progress bar
    const float barY = innerTop + innerHeight * 0.68f;
    const float barH = std::clamp(innerHeight * 0.024f, 2.5f, 4.0f);
    const float barW = innerRight - innerLeft;
    const D2D1_ROUNDED_RECT trackRect = D2D1::RoundedRect(
        D2D1::RectF(innerLeft, barY, innerRight, barY + barH),
        barH * 0.5f,
        barH * 0.5f
    );
    rt->FillRoundedRectangle(trackRect, trackBrush_.Get());

    const float progress = std::clamp(static_cast<float>(currentSecond_) / 59.0f, 0.02f, 1.0f);
    const D2D1_ROUNDED_RECT fillRect = D2D1::RoundedRect(
        D2D1::RectF(innerLeft, barY, innerLeft + barW * progress, barY + barH),
        barH * 0.5f,
        barH * 0.5f
    );
    rt->FillRoundedRectangle(fillRect, accentBrush_.Get());

    // Bottom: localized date
    if (dateFormat_) {
        D2D1_RECT_F dateRect = D2D1::RectF(
            innerLeft,
            barY + barH + 2.0f,
            innerRight,
            innerBottom
        );
        rt->DrawText(
            dateText_.c_str(),
            static_cast<UINT32>(dateText_.size()),
            dateFormat_.Get(),
            dateRect,
            textSecondaryBrush_.Get()
        );
    }

    // Optional warning dot if Windows "Auto arrange icons" prevents moving colliding icons.
    if (status_.autoArrangeEnabled) {
        const float dotR = 3.5f;
        const D2D1_ELLIPSE dot = D2D1::Ellipse(
            D2D1::Point2F(card.rect.right - pad * 1.8f, card.rect.bottom - pad * 1.8f),
            dotR,
            dotR
        );
        rt->FillEllipse(dot, warnBrush_.Get());
    }
}

void ClockWidget::OnClick(POINT /*clientPt*/) {
    SetUse24Hour(!use24Hour_);
}

void ClockWidget::OnTimer(UINT_PTR timerId) {
    if (timerId == kClockTimerId) {
        UpdateTimeStrings();
        Render();
    }
}

void ClockWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING | (use24Hour_ ? MF_CHECKED : 0), kCmdToggleFormat, L"Formato 24 horas");
    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopRight, L"Ajustar: Superior derecha");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopLeft, L"Ajustar: Superior izquierda");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapBottomRight, L"Ajustar: Inferior derecha");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    wchar_t infoLine[160]{};
    std::swprintf(
        infoLine,
        sizeof(infoLine) / sizeof(wchar_t),
        L"Celda: %dx%d px  |  Pos: (%d,%d)  |  Iconos: %d",
        status_.cellWidth,
        status_.cellHeight,
        status_.gridCol,
        status_.gridRow,
        status_.totalIcons
    );
    ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, infoLine);

    if (!status_.hostClass.empty()) {
        std::wstring hostLine = L"Anclaje: SHELLDLL_DefView (" + status_.hostClass + L")";
        ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, hostLine.c_str());
    }

    if (status_.autoArrangeEnabled) {
        ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Aviso: 'Organizar iconos automáticamente' está activo");
    }

    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdExit, L"Salir de VoidShell");

    ::SetForegroundWindow(hwnd());
    const UINT cmd = ::TrackPopupMenu(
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

    switch (cmd) {
    case kCmdToggleFormat:
        SetUse24Hour(!use24Hour_);
        break;
    case kCmdForceResolve:
        if (onForceResolve_) {
            onForceResolve_();
        }
        break;
    case kCmdSnapTopRight:
        if (onPreset_) {
            onPreset_(ClockSnapPreset::TopRight);
        }
        break;
    case kCmdSnapTopLeft:
        if (onPreset_) {
            onPreset_(ClockSnapPreset::TopLeft);
        }
        break;
    case kCmdSnapBottomRight:
        if (onPreset_) {
            onPreset_(ClockSnapPreset::BottomRight);
        }
        break;
    case kCmdExit:
        if (onExit_) {
            onExit_();
        }
        break;
    default:
        break;
    }
}

} // namespace voidshell
