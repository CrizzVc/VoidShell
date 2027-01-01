#include "widgets/ClockWidget.hpp"
#include "widgets/Cards.hpp"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace voidshell {

namespace {

constexpr float kPi = 3.14159265358979323846f;

enum MenuCommandId : UINT {
    kCmdEditInManager = 1,
    kCmdStyleMinimal = 10,
    kCmdStyleAnalog = 11,
    kCmdStyleSplit = 12,
    kCmdStyleNeon = 13,
    kCmdStyleSplitXL = 14,
    kCmdToggleFormat = 20,
    kCmdToggleSeconds = 21,
    kCmdToggleDate = 22,
    kCmdForceResolve = 30,
    kCmdSnapTopRight = 40,
    kCmdSnapTopLeft = 41,
    kCmdSnapBottomRight = 42,
    kCmdRemoveWidget = 50,
    kCmdExit = 60
};

Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateFormat(
    IDWriteFactory* dwrite,
    const wchar_t* family,
    DWRITE_FONT_WEIGHT weight,
    float size,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool noWrap = true
) {
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    if (dwrite == nullptr) {
        return fmt;
    }
    if (SUCCEEDED(dwrite->CreateTextFormat(
            family,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"",
            fmt.GetAddressOf()))) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        if (noWrap) {
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
    return fmt;
}

void DrawTextBox(
    ID2D1RenderTarget* rt,
    const std::wstring& text,
    IDWriteTextFormat* fmt,
    const D2D1_RECT_F& rect,
    ID2D1Brush* brush
) {
    if (fmt == nullptr || brush == nullptr || text.empty()) {
        return;
    }
    rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush);
}

void DrawArc(
    ID2D1RenderTarget* rt,
    ID2D1Factory* factory,
    D2D1_POINT_2F center,
    float radius,
    float startAngleDeg,
    float sweepAngleDeg,
    ID2D1Brush* brush,
    float strokeWidth
) {
    if (factory == nullptr || brush == nullptr || sweepAngleDeg <= 0.1f) {
        return;
    }
    const float clampedSweep = std::min(sweepAngleDeg, 359.8f);
    const float startRad = (startAngleDeg - 90.0f) * kPi / 180.0f;
    const float endRad = (startAngleDeg + clampedSweep - 90.0f) * kPi / 180.0f;

    const D2D1_POINT_2F startPt = D2D1::Point2F(
        center.x + radius * std::cos(startRad),
        center.y + radius * std::sin(startRad)
    );
    const D2D1_POINT_2F endPt = D2D1::Point2F(
        center.x + radius * std::cos(endRad),
        center.y + radius * std::sin(endRad)
    );

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.GetAddressOf()))) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.GetAddressOf()))) {
        return;
    }

    sink->BeginFigure(startPt, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        endPt,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        clampedSweep > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (SUCCEEDED(sink->Close())) {
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> strokeStyle;
        factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND
            ),
            nullptr, 0,
            strokeStyle.GetAddressOf()
        );
        rt->DrawGeometry(path.Get(), brush, strokeWidth, strokeStyle.Get());
    }
}

} // namespace

ClockWidget::ClockWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config)
    : LayeredWidget(d2dFactory, dwriteFactory), config_(std::move(config)) {
    SetCustomMessageHandler([this,adjusting=false](HWND h,UINT msg,WPARAM wp,LPARAM lp,LRESULT& result) mutable {
        if (msg==WM_CAPTURECHANGED || msg==WM_CANCELMODE) adjusting=false;
        if (config_.style!=ClockStyle::Volume) return false;
        result=0;
        if (msg==WM_MOUSEWHEEL) {
            SystemVolume(VolumeAction::Step,.02f*GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA);
            Render();
            return true;
        }
        bool vertical=config_.gridCols==1;
        float distance=vertical ? float(height()-GET_Y_LPARAM(lp)) : float(GET_X_LPARAM(lp));
        if (msg==WM_LBUTTONDOWN) {
            float size=float(std::min(width(),height()));
            float cross=vertical ? float(GET_X_LPARAM(lp)) : float(GET_Y_LPARAM(lp));
            if ((wp & MK_SHIFT) || (std::abs(distance-size*.5f)<size*.29f &&
                std::abs(cross-size*.5f)<size*.29f)) return false;
            adjusting=true;
            SetCapture(h);
        }
        if (!adjusting) return false;
        if (msg==WM_LBUTTONUP) {
            adjusting=false;
            ReleaseCapture();
            return true;
        }
        if (msg!=WM_MOUSEMOVE && msg!=WM_LBUTTONDOWN) return false;
        float length=float(vertical?height():width());
        SystemVolume(VolumeAction::Set,(distance-2)/std::max(1.f,length-4));
        Render();
        return true;
    });
    timeSnapshot_ = CaptureLocalTime(config_.use24Hour);
}

D2D1_COLOR_F ClockWidget::RgbToColorF(std::uint32_t rgb, float alpha) noexcept {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

ClockTimeSnapshot ClockWidget::CaptureLocalTime(bool use24Hour) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);

    ClockTimeSnapshot snap{};
    snap.hour24 = st.wHour;
    snap.minute = st.wMinute;
    snap.second = st.wSecond;

    int displayHour = st.wHour;
    if (!use24Hour) {
        displayHour = st.wHour % 12;
        if (displayHour == 0) {
            displayHour = 12;
        }
        snap.amPmText = (st.wHour >= 12) ? L"PM" : L"AM";
    }

    wchar_t buf[32]{};
    if (use24Hour) {
        std::swprintf(buf, 32, L"%02d:%02d", displayHour, st.wMinute);
    } else {
        std::swprintf(buf, 32, L"%d:%02d", displayHour, st.wMinute);
    }
    snap.timeText = buf;

    std::swprintf(buf, 32, L"%02d", displayHour);
    snap.hourText = buf;

    std::swprintf(buf, 32, L"%02d", st.wMinute);
    snap.minuteText = buf;

    std::swprintf(buf, 32, L"%02d", st.wSecond);
    snap.secondsText = buf;

    wchar_t dateBuf[64]{};
    if (::GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, L"ddd, d MMM", dateBuf, 64, nullptr) > 0) {
        snap.dateText = dateBuf;
    } else {
        std::swprintf(dateBuf, 64, L"%02d/%02d/%04d", st.wDay, st.wMonth, st.wYear);
        snap.dateText = dateBuf;
    }

    return snap;
}

void ClockWidget::DrawClockCard(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    const ClockTimeSnapshot& time,
    bool hovered,
    bool dragging,
    bool autoArrangeWarning
) {
    if (rt == nullptr || dwriteFactory == nullptr) {
        return;
    }

    if (config.style >= ClockStyle::Dial) {
        DrawPanel(rt, dwriteFactory, bounds, config, nullptr);
        return;
    }
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    if (width <= 8.0f || height <= 8.0f) {
        return;
    }

    const float minDim = std::min(width, height);
    const float pad = std::clamp(minDim * 0.045f, 4.0f, 10.0f);
    const float radius = std::clamp(minDim * 0.11f, 10.0f, 22.0f);

    const D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
        D2D1::RectF(bounds.left + pad, bounds.top + pad, bounds.right - pad, bounds.bottom - pad),
        radius,
        radius
    );
    const float cardW = card.rect.right - card.rect.left;
    const float cardH = card.rect.bottom - card.rect.top;
    const bool isSplitXL = config.style == ClockStyle::SplitXL;
    const float innerPad = isSplitXL
        ? std::clamp(minDim * 0.045f, 4.0f, 9.0f)
        : std::clamp(minDim * 0.09f, 8.0f, 18.0f);
    const float innerL = card.rect.left + innerPad;
    const float innerR = card.rect.right - innerPad;
    const float innerT = card.rect.top + innerPad * 0.85f;
    const float innerB = card.rect.bottom - innerPad * 0.85f;
    const float innerW = std::max(1.0f, innerR - innerL);
    const float innerH = std::max(1.0f, innerB - innerT);

    float bgAlpha = std::clamp(config.opacity, 0.25f, 0.96f);
    if (dragging) {
        bgAlpha = std::min(0.96f, bgAlpha + 0.14f);
    } else if (hovered) {
        bgAlpha = std::min(0.94f, bgAlpha + 0.08f);
    }

    const D2D1_COLOR_F accentColor = RgbToColorF(config.accentRgb, 0.94f);
    const D2D1_COLOR_F borderColor = isSplitXL
        ? RgbToColorF(config.accentRgb, 0.96f)
        : (dragging
        ? RgbToColorF(config.accentRgb, 0.80f)
        : (config.style == ClockStyle::Neon
            ? RgbToColorF(config.accentRgb, hovered ? 0.65f : 0.42f)
            : D2D1::ColorF(1.0f, 1.0f, 1.0f, hovered ? 0.28f : 0.14f)));

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> primaryBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> secondaryBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> warnBrush;

    rt->CreateSolidColorBrush(
        isSplitXL ? RgbToColorF(config.clockBackgroundRgb, bgAlpha) : D2D1::ColorF(0.055f, 0.075f, 0.115f, bgAlpha),
        bgBrush.GetAddressOf()
    );
    rt->CreateSolidColorBrush(borderColor, borderBrush.GetAddressOf());
    const auto textRgb = config.showBackground
        ? ReadableText(config.accentRgb,isSplitXL ? config.clockBackgroundRgb : 0x0E131Du)
        : config.accentRgb;
    rt->CreateSolidColorBrush(RgbToColorF(textRgb, 0.96f), primaryBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.80f, 0.88f, 0.78f), secondaryBrush.GetAddressOf());
    rt->CreateSolidColorBrush(accentColor, accentBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), trackBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.94f), warnBrush.GetAddressOf());

    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (config.showBackground) {
        rt->FillRoundedRectangle(card, bgBrush.Get());
    }
    if (config.showBorder) {
        const float borderWidth = isSplitXL
            ? static_cast<float>(std::clamp(config.clockBorderWidth, 1, 10))
            : ((dragging || config.style == ClockStyle::Neon) ? 1.5f : 1.0f);
        rt->DrawRoundedRectangle(card, borderBrush.Get(), borderWidth);
    }

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.GetAddressOf());

    switch (config.style) {
    case ClockStyle::Analog: {
        const float dateReserve = config.showDate ? std::clamp(cardH * 0.18f, 18.0f, 28.0f) : 0.0f;
        const D2D1_POINT_2F center = D2D1::Point2F(
            card.rect.left + cardW * 0.5f,
            card.rect.top + (cardH - dateReserve) * 0.5f + 2.0f
        );
        const float dialR = std::max(14.0f, std::min(cardW, cardH - dateReserve) * 0.39f);

        rt->DrawEllipse(D2D1::Ellipse(center, dialR, dialR), trackBrush.Get(), 1.5f);

        // 12 crisp hour markers
        for (int i = 0; i < 12; ++i) {
            const float ang = (static_cast<float>(i) * 30.0f - 90.0f) * kPi / 180.0f;
            const bool cardinal = (i % 3 == 0);
            const float rOut = dialR - 2.5f;
            const float rIn = dialR - (cardinal ? 9.0f : 5.5f);
            rt->DrawLine(
                D2D1::Point2F(center.x + rIn * std::cos(ang), center.y + rIn * std::sin(ang)),
                D2D1::Point2F(center.x + rOut * std::cos(ang), center.y + rOut * std::sin(ang)),
                cardinal ? primaryBrush.Get() : secondaryBrush.Get(),
                cardinal ? 2.0f : 1.1f
            );
        }

        const float hourAngle = (((time.hour24 % 12) + time.minute / 60.0f) * 30.0f - 90.0f) * kPi / 180.0f;
        const float minAngle = ((time.minute + time.second / 60.0f) * 6.0f - 90.0f) * kPi / 180.0f;
        const float secAngle = (time.second * 6.0f - 90.0f) * kPi / 180.0f;

        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundCap;
        if (factory) {
            factory->CreateStrokeStyle(
                D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                nullptr, 0,
                roundCap.GetAddressOf()
            );
        }

        rt->DrawLine(
            center,
            D2D1::Point2F(center.x + dialR * 0.50f * std::cos(hourAngle), center.y + dialR * 0.50f * std::sin(hourAngle)),
            primaryBrush.Get(),
            std::clamp(dialR * 0.068f, 2.4f, 4.5f),
            roundCap.Get()
        );
        rt->DrawLine(
            center,
            D2D1::Point2F(center.x + dialR * 0.72f * std::cos(minAngle), center.y + dialR * 0.72f * std::sin(minAngle)),
            primaryBrush.Get(),
            std::clamp(dialR * 0.044f, 1.8f, 3.2f),
            roundCap.Get()
        );
        if (config.showSeconds) {
            rt->DrawLine(
                D2D1::Point2F(center.x - dialR * 0.14f * std::cos(secAngle), center.y - dialR * 0.14f * std::sin(secAngle)),
                D2D1::Point2F(center.x + dialR * 0.80f * std::cos(secAngle), center.y + dialR * 0.80f * std::sin(secAngle)),
                accentBrush.Get(),
                1.3f,
                roundCap.Get()
            );
        }
        rt->FillEllipse(D2D1::Ellipse(center, 3.2f, 3.2f), accentBrush.Get());

        if (config.showDate) {
            const float dateSize = std::clamp(std::min(width * 0.095f, height * 0.082f), 9.5f, 18.0f);
            auto dateFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, dateSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextBox(rt, time.dateText, dateFmt.Get(), D2D1::RectF(innerL, card.rect.bottom - dateReserve - 2.0f, innerR, card.rect.bottom - 4.0f), primaryBrush.Get());
        }
        break;
    }

    case ClockStyle::Split: {
        const bool isExtraWide = (config.gridCols >= 3 && config.gridRows == 1);
        const bool isWide = (cardW > cardH * 1.15f) || isExtraWide;
        const float bigSize = isWide
            ? std::clamp(cardH * (isExtraWide ? (config.showDate ? 0.62f : 0.72f) : 0.48f), 24.0f, 84.0f)
            : std::clamp(std::min(cardW * 0.48f, cardH * 0.36f), 26.0f, 78.0f);

        if (isWide) {
            auto fmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, bigSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            const std::wstring combined = config.showSeconds ? (time.hourText + L":" + time.minuteText + L":" + time.secondsText) : (time.hourText + L":" + time.minuteText);
            const float dateReserve = (isExtraWide && config.showDate) ? std::clamp(cardH * 0.15f, 11.0f, 16.0f) : 0.0f;
            const float topOff = config.showDate && !isExtraWide ? -cardH * 0.08f : 0.0f;
            DrawTextBox(rt, combined, fmt.Get(), D2D1::RectF(innerL, innerT + topOff, innerR, innerB - dateReserve + topOff), primaryBrush.Get());
        } else {
            auto hourFmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_BOLD, bigSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto minFmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_LIGHT, bigSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const float contentH = config.showDate ? innerH * 0.80f : innerH * 0.94f;
            const float midY = innerT + contentH * 0.50f;
            DrawTextBox(rt, time.hourText, hourFmt.Get(), D2D1::RectF(innerL, innerT, innerR, midY + 4.0f), primaryBrush.Get());
            DrawTextBox(rt, time.minuteText, minFmt.Get(), D2D1::RectF(innerL, midY - 4.0f, innerR, innerT + contentH), accentBrush.Get());
        }

        if (config.showSeconds && !isWide) {
            const float secSize = std::clamp(minDim * 0.08f, 9.0f, 16.0f);
            auto secFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, secSize, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            DrawTextBox(rt, time.secondsText, secFmt.Get(), D2D1::RectF(innerL, innerT, innerR, innerT + 22.0f), secondaryBrush.Get());
        }
        if (config.showDate) {
            const float dateSize = std::clamp(std::min(width * 0.095f, height * 0.082f), 9.5f, 18.0f);
            auto dateFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, dateSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_FAR);
            DrawTextBox(rt, time.dateText, dateFmt.Get(), D2D1::RectF(innerL, innerT, innerR, innerB), primaryBrush.Get());
        }
        break;
    }

    case ClockStyle::SplitXL: {
        const float dateReserve = config.showDate ? std::clamp(cardH * 0.14f, 11.0f, 28.0f) : 0.0f;
        const float timeAreaH = std::max(1.0f, innerH - dateReserve);
        const float timeOffsetY = -std::clamp(cardH * 0.015f, 1.5f, 4.0f);
        const bool vertical = config.gridCols == 2 && config.gridRows == 2;
        const std::wstring splitXLTimeText = time.hourText + L":" + time.minuteText;
        const float fitLimit = vertical
            ? std::min(timeAreaH * 0.50f, innerW * 0.82f)
            : std::min(timeAreaH * 0.94f, innerW * 0.36f);
        const float timeSize = config.clockFontSize > 0
            ? std::min(static_cast<float>(config.clockFontSize), std::max(12.0f, fitLimit))
            : std::max(12.0f, fitLimit);
        const wchar_t* family = config.customFontFamily.empty()
            ? L"Segoe UI Variable Display"
            : config.customFontFamily.c_str();
        auto timeFmt = CreateFormat(dwriteFactory, family, DWRITE_FONT_WEIGHT_SEMI_BOLD, timeSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (timeFmt.Get() == nullptr && !config.customFontFamily.empty()) {
            timeFmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, timeSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        if (vertical) {
            const float timeTop = innerT + timeOffsetY;
            const float timeBottom = innerT + timeAreaH + timeOffsetY;
            const float midY = innerT + timeAreaH * 0.5f + timeOffsetY;
            DrawTextBox(rt, time.hourText, timeFmt.Get(), D2D1::RectF(innerL, timeTop, innerR, midY), primaryBrush.Get());
            DrawTextBox(rt, time.minuteText, timeFmt.Get(), D2D1::RectF(innerL, midY, innerR, timeBottom), accentBrush.Get());
        } else {
            DrawTextBox(
                rt,
                splitXLTimeText,
                timeFmt.Get(),
                D2D1::RectF(innerL, innerT + timeOffsetY, innerR, innerT + timeAreaH + timeOffsetY),
                primaryBrush.Get()
            );
        }

        if (config.showDate) {
            const float dateSize = std::clamp(std::min(width * 0.055f, height * 0.12f), 9.0f, 20.0f);
            auto dateFmt = CreateFormat(dwriteFactory, family, DWRITE_FONT_WEIGHT_MEDIUM, dateSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextBox(
                rt,
                time.dateText,
                dateFmt.Get(),
                D2D1::RectF(innerL, card.rect.bottom - dateReserve, innerR, innerB),
                primaryBrush.Get()
            );
        }
        break;
    }

    case ClockStyle::Neon: {
        const float dateReserve = config.showDate ? std::clamp(cardH * 0.16f, 16.0f, 24.0f) : 0.0f;
        const D2D1_POINT_2F center = D2D1::Point2F(
            card.rect.left + cardW * 0.5f,
            card.rect.top + (cardH - dateReserve) * 0.5f + 1.0f
        );
        const float ringR = std::max(22.0f, std::min(cardW, cardH - dateReserve) * 0.38f);
        const float ringThick = std::clamp(ringR * 0.075f, 2.5f, 5.0f);

        rt->DrawEllipse(D2D1::Ellipse(center, ringR, ringR), trackBrush.Get(), ringThick);
        if (config.showSeconds) {
            const float sweep = (static_cast<float>(time.second) / 60.0f) * 360.0f;
            DrawArc(rt, factory.Get(), center, ringR, 0.0f, std::max(4.0f, sweep), accentBrush.Get(), ringThick);
        } else {
            rt->DrawEllipse(D2D1::Ellipse(center, ringR, ringR), accentBrush.Get(), ringThick * 0.7f);
        }

        const float timeSize = std::clamp(ringR * 0.44f, 16.0f, 44.0f);
        auto timeFmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_MEDIUM, timeSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const float textYOffset = config.showSeconds ? -4.0f : 0.0f;
        DrawTextBox(
            rt,
            time.timeText,
            timeFmt.Get(),
            D2D1::RectF(center.x - ringR, center.y - ringR * 0.45f + textYOffset, center.x + ringR, center.y + ringR * 0.45f + textYOffset),
            primaryBrush.Get()
        );

        if (config.showSeconds) {
            const float secSize = std::clamp(ringR * 0.21f, 9.0f, 16.0f);
            auto secFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, secSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextBox(
                rt,
                time.secondsText,
                secFmt.Get(),
                D2D1::RectF(center.x - ringR * 0.5f, center.y + ringR * 0.22f, center.x + ringR * 0.5f, center.y + ringR * 0.62f),
                accentBrush.Get()
            );
        }

        if (config.showDate) {
            const float dateSize = std::clamp(std::min(width * 0.09f, height * 0.08f), 9.0f, 16.0f);
            auto dateFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, dateSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextBox(rt, time.dateText, dateFmt.Get(), D2D1::RectF(innerL, card.rect.bottom - dateReserve - 2.0f, innerR, card.rect.bottom - 4.0f), primaryBrush.Get());
        }
        break;
    }

    case ClockStyle::Minimal:
    default: {
        const float timeSize = std::clamp(std::min(width * 0.24f, height * 0.28f), 20.0f, 80.0f);
        const float smallSize = std::clamp(minDim * 0.085f, 9.5f, 18.0f);
        const float dateSize = std::clamp(std::min(width * 0.095f, height * 0.09f), 9.5f, 20.0f);
        const float badgeSize = std::clamp(minDim * 0.062f, 8.0f, 13.0f);

        auto badgeFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, badgeSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        auto secFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_MEDIUM, smallSize, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        auto timeFmt = CreateFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_LIGHT, timeSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto dateFmt = CreateFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, dateSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const std::wstring badge = config.use24Hour ? L"VOID" : time.amPmText;
        DrawTextBox(rt, badge, badgeFmt.Get(), D2D1::RectF(innerL, innerT, innerR, innerT + innerH * 0.20f), secondaryBrush.Get());

        if (config.showSeconds) {
            DrawTextBox(rt, time.secondsText, secFmt.Get(), D2D1::RectF(innerL, innerT - 1.0f, innerR, innerT + innerH * 0.22f), accentBrush.Get());
        }

        const float timeBottom = (config.showSeconds || config.showDate) ? innerT + innerH * 0.66f : innerB;
        DrawTextBox(rt, time.timeText, timeFmt.Get(), D2D1::RectF(card.rect.left + 4.0f, innerT + innerH * 0.14f, card.rect.right - 4.0f, timeBottom), primaryBrush.Get());

        float belowY = innerT + innerH * 0.68f;
        if (config.showSeconds) {
            const float barH = std::clamp(innerH * 0.025f, 2.5f, 4.0f);
            const D2D1_ROUNDED_RECT trackRect = D2D1::RoundedRect(D2D1::RectF(innerL, belowY, innerR, belowY + barH), barH * 0.5f, barH * 0.5f);
            rt->FillRoundedRectangle(trackRect, trackBrush.Get());

            const float progress = std::clamp(static_cast<float>(time.second) / 59.0f, 0.02f, 1.0f);
            const D2D1_ROUNDED_RECT fillRect = D2D1::RoundedRect(D2D1::RectF(innerL, belowY, innerL + innerW * progress, belowY + barH), barH * 0.5f, barH * 0.5f);
            rt->FillRoundedRectangle(fillRect, accentBrush.Get());
            belowY += barH + 2.0f;
        }

        if (config.showDate) {
            DrawTextBox(rt, time.dateText, dateFmt.Get(), D2D1::RectF(innerL, belowY, innerR, innerB), primaryBrush.Get());
        }
        break;
    }
    }

    if (autoArrangeWarning) {
        const float dotR = 3.5f;
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(card.rect.right - pad * 1.8f, card.rect.bottom - pad * 1.8f), dotR, dotR), warnBrush.Get());
    }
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

void ClockWidget::SetConfig(const ClockConfig& next, bool redraw) {
    config_ = next;
    timeSnapshot_ = CaptureLocalTime(config_.use24Hour);
    if (redraw) {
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

void ClockWidget::NotifyConfigChanged() {
    if (onConfigChanged_) {
        onConfigChanged_(config_);
    }
}

void ClockWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    if (config_.style >= ClockStyle::Dial) {
        DrawPanel(rt, dwriteFactory(), D2D1::RectF(0,0,width,height), config_, hwnd());
        return;
    }
    DrawClockCard(
        rt,
        dwriteFactory(),
        D2D1::RectF(0.0f, 0.0f, width, height),
        config_,
        timeSnapshot_,
        isHovered(),
        isDragging(),
        status_.autoArrangeEnabled
    );
}

void ClockWidget::OnClick(POINT /*clientPt*/) {
    if (config_.style >= ClockStyle::Dial) {
        if (config_.style == ClockStyle::Volume) {
            SystemVolume(VolumeAction::Mute);
            Render();
        }
        if (config_.style == ClockStyle::Weather && EditCity(hwnd(), config_.city)) {
            NotifyConfigChanged();
            Render();
        }
        return;
    }
    config_.use24Hour = !config_.use24Hour;
    timeSnapshot_ = CaptureLocalTime(config_.use24Hour);
    Render();
    NotifyConfigChanged();
}

void ClockWidget::OnTimer(UINT_PTR timerId) {
    if (timerId == kClockTimerId) {
        timeSnapshot_ = CaptureLocalTime(config_.use24Hour);
        Render();
    }
}

void ClockWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar widget…");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (config_.style != ClockStyle::Volume) {
    HMENU styleMenu = ::CreatePopupMenu();
    ::AppendMenuW(styleMenu, MF_STRING | (config_.style == ClockStyle::Minimal ? MF_CHECKED : 0), kCmdStyleMinimal, L"Minimal");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.style == ClockStyle::Analog ? MF_CHECKED : 0), kCmdStyleAnalog, L"Analógico");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.style == ClockStyle::Split ? MF_CHECKED : 0), kCmdStyleSplit, L"Split");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.style == ClockStyle::Neon ? MF_CHECKED : 0), kCmdStyleNeon, L"Anillo");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.style == ClockStyle::SplitXL ? MF_CHECKED : 0), kCmdStyleSplitXL, L"Split XL");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu), L"Estilo de diseño");

    }
    if (config_.style < ClockStyle::Dial)
        ::AppendMenuW(menu, MF_STRING | (config_.use24Hour ? MF_CHECKED : 0), kCmdToggleFormat, L"Formato 24 horas");
    if (config_.style <= ClockStyle::Dial) ::AppendMenuW(
        menu,
        config_.style == ClockStyle::SplitXL ? MF_STRING | MF_GRAYED : MF_STRING | (config_.showSeconds ? MF_CHECKED : 0),
        kCmdToggleSeconds,
        config_.style == ClockStyle::SplitXL ? L"Segundos no disponibles en Split XL" : L"Mostrar segundos"
    );
    if (config_.style >= ClockStyle::Dial)
        ::AppendMenuW(menu, MF_STRING | (config_.blurArtBackground ? MF_CHECKED : 0), kCmdToggleDate, L"Fondo difuminado");
    else ::AppendMenuW(menu, MF_STRING | (config_.showDate ? MF_CHECKED : 0), kCmdToggleDate, L"Mostrar fecha");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU posMenu = ::CreatePopupMenu();
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapTopRight, L"Superior derecha");
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapTopLeft, L"Superior izquierda");
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapBottomRight, L"Inferior derecha");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(posMenu), L"Ajustar posición");

    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    wchar_t infoLine[160]{};
    std::swprintf(
        infoLine,
        sizeof(infoLine) / sizeof(wchar_t),
        L"Celda: %dx%d px  |  Pos: (%d,%d)  |  %dx%d",
        status_.cellWidth,
        status_.cellHeight,
        status_.gridCol,
        status_.gridRow,
        config_.gridCols,
        config_.gridRows
    );
    ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, infoLine);

    if (status_.autoArrangeEnabled) {
        ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Aviso: 'Organizar iconos automáticamente' activo");
    }

    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdRemoveWidget, L"Quitar este widget");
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
    case kCmdEditInManager:
        if (onEdit_) onEdit_();
        break;
    case kCmdStyleMinimal:
        config_.style = ClockStyle::Minimal; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleAnalog:
        config_.style = ClockStyle::Analog; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleSplit:
        config_.style = ClockStyle::Split; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleNeon:
        config_.style = ClockStyle::Neon; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleSplitXL:
        config_.style = ClockStyle::SplitXL;
        config_.showSeconds = false;
        Render();
        NotifyConfigChanged();
        break;
    case kCmdToggleFormat:
        config_.use24Hour = !config_.use24Hour; timeSnapshot_ = CaptureLocalTime(config_.use24Hour); Render(); NotifyConfigChanged();
        break;
    case kCmdToggleSeconds:
        config_.showSeconds = !config_.showSeconds; Render(); NotifyConfigChanged();
        break;
    case kCmdToggleDate:
        if (config_.style >= ClockStyle::Dial) {
            config_.blurArtBackground = !config_.blurArtBackground;
            if (config_.blurArtBackground) config_.showBackground = true;
        } else config_.showDate = !config_.showDate;
        Render(); NotifyConfigChanged();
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
