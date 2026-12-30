#include "widgets/MusicWidget.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace voidshell {

namespace {

constexpr float kPi = 3.14159265358979323846f;

enum MusicMenuCmd : UINT {
    kCmdEditInManager = 1,
    kCmdStyleClassic = 5,
    kCmdStyleSplitLight = 6,
    kCmdStylePanoramic = 8,
    kCmdStyleSolid = 1010,
    kCmdToggleBorder = 9,
    kCmdToggleBlur = 7,
    kCmdPlayPause = 10,
    kCmdPrev = 11,
    kCmdNext = 12,
    kCmdOpenSound = 13,
    kCmdForceResolve = 20,
    kCmdSnapTopRight = 30,
    kCmdSnapTopLeft = 31,
    kCmdSnapBottomRight = 32,
    kCmdRemoveWidget = 40,
    kCmdExit = 50
};

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring FormatSeconds(double seconds, bool negative, bool zeroPadMinutes = false) {
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    const int total = static_cast<int>(seconds + 0.5);
    const int mins = total / 60;
    const int secs = total % 60;
    wchar_t buf[32]{};
    if (negative) {
        std::swprintf(buf, 32, L"-%d:%02d", mins, secs);
    } else if (zeroPadMinutes) {
        std::swprintf(buf, 32, L"%02d:%02d", mins, secs);
    } else {
        std::swprintf(buf, 32, L"%d:%02d", mins, secs);
    }
    return buf;
}

Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateTrimmedTextFormat(
    IDWriteFactory* dwrite,
    const wchar_t* family,
    DWRITE_FONT_WEIGHT weight,
    float size,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign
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
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        DWRITE_TRIMMING trimming{};
        trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(fmt.Get(), ellipsis.GetAddressOf()))) {
            fmt->SetTrimming(&trimming, ellipsis.Get());
        }
    }
    return fmt;
}

void DrawTriangle(
    ID2D1RenderTarget* rt,
    ID2D1Factory* factory,
    D2D1_POINT_2F p0,
    D2D1_POINT_2F p1,
    D2D1_POINT_2F p2,
    ID2D1Brush* brush
) {
    if (!factory || !brush) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.GetAddressOf()))) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.GetAddressOf()))) {
        return;
    }
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(p1);
    sink->AddLine(p2);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (SUCCEEDED(sink->Close())) {
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundJoin;
        factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND
            ),
            nullptr, 0, roundJoin.GetAddressOf()
        );
        rt->FillGeometry(path.Get(), brush);
        rt->DrawGeometry(path.Get(), brush, 1.2f, roundJoin.Get());
    }
}

void DrawArcSegment(
    ID2D1RenderTarget* rt,
    ID2D1Factory* factory,
    D2D1_POINT_2F center,
    float radius,
    float startDeg,
    float endDeg,
    ID2D1Brush* brush,
    float thickness
) {
    if (!factory || !brush) {
        return;
    }
    const float r0 = startDeg * kPi / 180.0f;
    const float r1 = endDeg * kPi / 180.0f;
    const D2D1_POINT_2F p0 = D2D1::Point2F(center.x + radius * std::cos(r0), center.y + radius * std::sin(r0));
    const D2D1_POINT_2F p1 = D2D1::Point2F(center.x + radius * std::cos(r1), center.y + radius * std::sin(r1));

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.GetAddressOf()))) {
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.GetAddressOf()))) {
        return;
    }
    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        p1,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        (endDeg - startDeg) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (SUCCEEDED(sink->Close())) {
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundCap;
        factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
            nullptr, 0, roundCap.GetAddressOf()
        );
        rt->DrawGeometry(path.Get(), brush, thickness, roundCap.Get());
    }
}

void DrawAirPlayIcon(ID2D1RenderTarget* rt, ID2D1Factory* factory, D2D1_POINT_2F center, float radius, ID2D1Brush* brush) {
    DrawArcSegment(rt, factory, center, radius * 1.00f, 132.0f, 408.0f, brush, std::max(1.2f, radius * 0.11f));
    DrawArcSegment(rt, factory, center, radius * 0.67f, 136.0f, 404.0f, brush, std::max(1.1f, radius * 0.105f));
    DrawArcSegment(rt, factory, center, radius * 0.34f, 145.0f, 395.0f, brush, std::max(1.0f, radius * 0.10f));

    const float topY = center.y + radius * 0.08f;
    const float botY = center.y + radius * 0.96f;
    const float halfW = radius * 0.50f;
    DrawTriangle(
        rt, factory,
        D2D1::Point2F(center.x, topY),
        D2D1::Point2F(center.x + halfW, botY),
        D2D1::Point2F(center.x - halfW, botY),
        brush
    );
}

void DrawSpotifyBadge(ID2D1RenderTarget* rt, ID2D1Factory* factory, D2D1_POINT_2F center, float radius, ID2D1Brush* badgeBrush, ID2D1Brush* waveBrush) {
    rt->FillEllipse(D2D1::Ellipse(center, radius, radius), badgeBrush);
    const float w = radius * 0.54f;
    auto drawWave = [&](float yOff, float arch, float thick) {
        if (!factory) return;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        if (FAILED(factory->CreatePathGeometry(path.GetAddressOf()))) return;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(path->Open(sink.GetAddressOf()))) return;
        sink->BeginFigure(D2D1::Point2F(center.x - w, center.y + yOff), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
            D2D1::Point2F(center.x, center.y + yOff - arch),
            D2D1::Point2F(center.x + w, center.y + yOff + arch * 0.35f)
        ));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) {
            Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundCap;
            factory->CreateStrokeStyle(
                D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                nullptr, 0, roundCap.GetAddressOf()
            );
            rt->DrawGeometry(path.Get(), waveBrush, thick, roundCap.Get());
        }
    };
    drawWave(-radius * 0.22f, radius * 0.24f, std::max(1.3f, radius * 0.14f));
    drawWave(radius * 0.06f, radius * 0.19f, std::max(1.1f, radius * 0.12f));
    drawWave(radius * 0.32f, radius * 0.14f, std::max(1.0f, radius * 0.10f));
}

void DrawHeartIcon(ID2D1RenderTarget* rt, ID2D1Factory* factory, D2D1_POINT_2F center, float size, ID2D1Brush* brush, bool filled) {
    if (!factory || !brush) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    if (FAILED(factory->CreatePathGeometry(path.GetAddressOf()))) return;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.GetAddressOf()))) return;

    const float x = center.x;
    const float y = center.y + size * 0.08f;
    sink->BeginFigure(D2D1::Point2F(x, y + size * 0.45f), filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(x - size * 0.65f, y + size * 0.05f),
        D2D1::Point2F(x - size * 0.58f, y - size * 0.55f),
        D2D1::Point2F(x, y - size * 0.20f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(x + size * 0.58f, y - size * 0.55f),
        D2D1::Point2F(x + size * 0.65f, y + size * 0.05f),
        D2D1::Point2F(x, y + size * 0.45f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (SUCCEEDED(sink->Close())) {
        if (filled) {
            rt->FillGeometry(path.Get(), brush);
        } else {
            rt->DrawGeometry(path.Get(), brush, std::max(1.2f, size * 0.11f));
        }
    }
}

void DrawRepeatIcon(ID2D1RenderTarget* rt, ID2D1Factory* factory, D2D1_POINT_2F center, float size, ID2D1Brush* brush) {
    if (!brush) return;
    const float r = size * 0.52f;
    DrawArcSegment(rt, factory, center, r, 155.0f, 355.0f, brush, std::max(1.2f, size * 0.11f));
    DrawArcSegment(rt, factory, center, r, 335.0f - 360.0f, 125.0f, brush, std::max(1.2f, size * 0.11f));
    // Small arrowheads
    const float a = size * 0.22f;
    DrawTriangle(
        rt, factory,
        D2D1::Point2F(center.x + r + a * 0.5f, center.y - a * 0.3f),
        D2D1::Point2F(center.x + r - a * 0.9f, center.y - a * 0.8f),
        D2D1::Point2F(center.x + r - a * 0.6f, center.y + a * 0.6f),
        brush
    );
}

void DrawBitmapAspectFill(ID2D1RenderTarget* rt, ID2D1Bitmap* bmp, const D2D1_RECT_F& destRect) {
    if (!rt || !bmp) return;
    const D2D1_SIZE_F bmpSize = bmp->GetSize();
    if (bmpSize.width <= 0.0f || bmpSize.height <= 0.0f) return;

    const float destW = destRect.right - destRect.left;
    const float destH = destRect.bottom - destRect.top;
    if (destW <= 0.0f || destH <= 0.0f) return;

    const float bmpAspect = bmpSize.width / bmpSize.height;
    const float destAspect = destW / destH;
    D2D1_RECT_F srcRect{ 0.0f, 0.0f, bmpSize.width, bmpSize.height };

    if (bmpAspect > destAspect) {
        const float cropW = bmpSize.height * destAspect;
        srcRect.left = (bmpSize.width - cropW) * 0.5f;
        srcRect.right = srcRect.left + cropW;
    } else if (bmpAspect < destAspect) {
        const float cropH = bmpSize.width / destAspect;
        srcRect.top = (bmpSize.height - cropH) * 0.5f;
        srcRect.bottom = srcRect.top + cropH;
    }

    rt->DrawBitmap(bmp, destRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRect);
}

MusicStyle PlayerLayoutStyle(const ClockConfig& cfg) noexcept {
    if (cfg.musicStyle == MusicStyle::Solid && cfg.gridCols == 3 && cfg.gridRows == 2)
        return MusicStyle::SplitLight;
    return cfg.musicStyle;
}

struct SolidLayout {
    D2D1_RECT_F card;
    float w,h,s,split;
    D2D1_POINT_2F play,badge;
    explicit SolidLayout(D2D1_RECT_F b)
        : card{b.left+2,b.top+2,b.right-2,b.bottom-2},
          w(card.right-card.left),h(card.bottom-card.top),s(std::min(h,w*.5f)),
          split(card.top+h*.70f),play{card.left+w*.825f,card.top+h*.36f},
          badge{card.right-s*.16f,card.top+s*.16f} {}
};

void DrawSolidPlayer(ID2D1RenderTarget* rt,IDWriteFactory* dw,D2D1_RECT_F b,
                     const MediaSnapshot& m,ID2D1Bitmap* art,bool hoverPlay,bool hoverSpotify,const ClockConfig& config) {
    using namespace D2D1;
    using Microsoft::WRL::ComPtr;
    SolidLayout l(b);
    if (l.s<4) return;
    const float s=l.s, x=l.card.left, y=l.card.top;
    const UINT32 rgb=art ? (m.artDominantRed<<16 | m.artDominantGreen<<8 | m.artDominantBlue) : 0x353535;
    const bool light=((rgb>>16)*.299f+((rgb>>8)&255)*.587f+(rgb&255)*.114f)>155;
    ComPtr<ID2D1SolidColorBrush> bg,ink;
    ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    if (FAILED(rt->CreateSolidColorBrush(ColorF(rgb),&bg)) ||
        FAILED(rt->CreateSolidColorBrush(ColorF(light?ColorF::Black:ColorF::White),&ink))) return;
    auto card=RoundedRect(l.card,s*.14f,s*.14f);
    bg->SetOpacity(config.showBackground ? config.opacity : 0.f);
    rt->FillRoundedRectangle(card,bg.Get());
    bg->SetOpacity(1);
    rt->PushAxisAlignedClip(RectF(x,l.split,l.card.right,l.card.bottom),D2D1_ANTIALIAS_MODE_ALIASED);
    ink->SetOpacity(config.showBackground ? (hoverSpotify?.17f:.085f) : 0.f);
    rt->FillRoundedRectangle(card,ink.Get());
    rt->PopAxisAlignedClip();
    ink->SetOpacity(1);

    auto text=[&](const std::wstring& str,float left,float right,float cy,float size,DWRITE_FONT_WEIGHT weight) {
        auto fmt=CreateTrimmedTextFormat(dw,L"Segoe UI",weight,size,DWRITE_TEXT_ALIGNMENT_LEADING,DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (fmt && right>left) rt->DrawText(str.data(),UINT32(str.size()),fmt.Get(),
            RectF(left,cy-size*.8f,right,cy+size*.8f),ink.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    if (config.showBorder) {
        ink->SetOpacity(.22f);
        rt->DrawRoundedRectangle(card,ink.Get(),1.f);
        ink->SetOpacity(1);
    }
    const float ax=x+s*.09f, ay=l.play.y-s*.265f;
    if (art) DrawBitmapAspectFill(rt,art,RectF(ax,ay,ax+s*.53f,ay+s*.53f));
    else DrawSpotifyBadge(rt,factory.Get(),Point2F(ax+s*.265f,l.play.y),s*.15f,ink.Get(),bg.Get());
    text(m.title.empty()?L"Sin reproducción":m.title,x+s*.68f,l.play.x-s*.16f,l.play.y-s*.054f,s*.081f,DWRITE_FONT_WEIGHT_BOLD);
    ink->SetOpacity(.88f);
    text(m.artist,x+s*.68f,l.play.x-s*.16f,l.play.y+s*.056f,s*.079f,DWRITE_FONT_WEIGHT_NORMAL);
    ink->SetOpacity(1);
    float r=s*(hoverPlay?.13f:.119f);
    rt->FillEllipse(Ellipse(l.play,r,r),ink.Get());
    const auto [px,py]=l.play;
    if (m.isPlaying) {
        for (float side:{-1.f,1.f}) {
            float bx=px+side*r*.18f;
            rt->FillRectangle(RectF(bx-r*.075f,py-r*.36f,bx+r*.075f,py+r*.36f),bg.Get());
        }
    } else {
        DrawTriangle(rt,factory.Get(),Point2F(px-r*.23f,py-r*.38f),Point2F(px+r*.43f,py),
                     Point2F(px-r*.23f,py+r*.38f),bg.Get());
    }
    DrawSpotifyBadge(rt,factory.Get(),l.badge,s*.062f,ink.Get(),bg.Get());
    float cx=x+l.w*.5f, cy=y+l.h*.85f;
    DrawSpotifyBadge(rt,factory.Get(),Point2F(cx-s*.24f,cy),s*.089f,ink.Get(),bg.Get());
    text(L"Abrir Spotify",cx-s*.10f,cx+s*.48f,cy,s*.081f,DWRITE_FONT_WEIGHT_BOLD);
}

} // namespace

MusicWidget::MusicWidget(
    ID2D1Factory* d2dFactory,
    IDWriteFactory* dwriteFactory,
    ClockConfig config,
    MediaMonitor* mediaMonitor
)
    : LayeredWidget(d2dFactory, dwriteFactory),
      config_(std::move(config)),
      mediaMonitor_(mediaMonitor) {}

bool IsCompactStrip(float cw, float ch) noexcept {
    return ch < 106.0f || (cw / std::max(1.0f, ch)) >= 2.85f;
}

MusicLayout MusicWidget::ComputeLayout(const D2D1_RECT_F& bounds, MusicStyle style, int gridCols, int gridRows) noexcept {
    MusicLayout l{};
    const float w = std::max(1.0f, bounds.right - bounds.left);
    const float h = std::max(1.0f, bounds.bottom - bounds.top);
    const float outerPad = std::clamp(std::min(w, h) * 0.03f, 3.0f, 7.0f);

    l.card = D2D1::RectF(bounds.left + outerPad, bounds.top + outerPad, bounds.right - outerPad, bounds.bottom - outerPad);
    const float cw = l.card.right - l.card.left;
    const float ch = l.card.bottom - l.card.top;
    const bool compact = IsCompactStrip(cw, ch);

    if (style == MusicStyle::SplitLight) {
        const bool splitLight32 = gridCols == 3 && gridRows == 2;
        const bool reducedSplit = gridRows == 2 && (gridCols == 3 || gridCols == 4);
        if (splitLight32) {
            const float pad = std::clamp(std::min(cw, ch) * 0.08f, 10.0f, 22.0f);
            const float artSize = std::clamp(std::min(ch * 0.54f, cw * 0.42f), 72.0f, 180.0f);
            l.art = D2D1::RectF(l.card.left + pad, l.card.top + pad, l.card.left + pad + artSize, l.card.top + pad + artSize);
            l.rightPanel = D2D1::RectF(l.card.left + cw * 0.50f, l.card.top, l.card.right, l.card.bottom);

            const float outRadius = std::clamp(ch * 0.11f, 18.0f, 34.0f);
            const float outCx = l.card.right - pad - outRadius;
            const float outCy = l.rightPanel.top + pad + outRadius;
            l.outputHit = D2D1::RectF(outCx - outRadius, outCy - outRadius, outCx + outRadius, outCy + outRadius);

            const float playRadius = std::clamp(ch * 0.155f, 20.0f, 34.0f);
            const float playCx = l.rightPanel.left + (l.rightPanel.right - l.rightPanel.left) * 0.50f;
            const float playCy = l.card.bottom - pad - playRadius;
            l.playPauseHit = D2D1::RectF(playCx - playRadius, playCy - playRadius, playCx + playRadius, playCy + playRadius);
            l.progressTrack = {};
            l.progressHit = {};
            l.prevHit = {};
            l.nextHit = {};
            l.repeatHit = {};
            l.likeHit = {};
            return l;
        }

        const float artW = reducedSplit
            ? std::clamp(std::min(ch, cw * 0.48f), 46.0f, cw * 0.50f)
            : std::clamp(std::min(ch, cw * 0.40f), 46.0f, cw * 0.46f);
        l.art = D2D1::RectF(l.card.left, l.card.top, l.card.left + artW, l.card.bottom);
        l.rightPanel = D2D1::RectF(l.art.right, l.card.top, l.card.right, l.card.bottom);

        const float padX = std::clamp((l.rightPanel.right - l.rightPanel.left) * 0.08f, 10.0f, 22.0f);
        const float padY = std::clamp(ch * 0.11f, 7.0f, 18.0f);
        const float panelL = l.rightPanel.left + padX;
        const float panelR = l.rightPanel.right - padX;

        const float outR = std::clamp(ch * 0.11f, 8.0f, 14.0f);
        if (!reducedSplit) {
            l.outputHit = D2D1::RectF(panelR - outR * 2.0f, l.rightPanel.top + padY, panelR, l.rightPanel.top + padY + outR * 2.0f);
        }

        if (compact) {
            // Compact 5x1 SplitLight: no progress bar and no time counter; controls sit cleanly in bottom half.
            l.progressTrack = {};
            l.progressHit = {};

            const float ctrlY = l.rightPanel.bottom - std::clamp(ch * 0.25f, 14.0f, 24.0f);
            const float hitR = std::clamp(ch * 0.15f, 10.0f, 16.0f);
            const float centerX = (panelL + panelR) * 0.5f;
            const float spacing = std::clamp((panelR - panelL) * 0.19f, 22.0f, 44.0f);

            l.repeatHit = D2D1::RectF(panelL, ctrlY - hitR, panelL + hitR * 2.0f, ctrlY + hitR);
            l.prevHit = D2D1::RectF(centerX - spacing - hitR, ctrlY - hitR, centerX - spacing + hitR, ctrlY + hitR);
            l.playPauseHit = D2D1::RectF(centerX - hitR, ctrlY - hitR, centerX + hitR, ctrlY + hitR);
            l.nextHit = D2D1::RectF(centerX + spacing - hitR, ctrlY - hitR, centerX + spacing + hitR, ctrlY + hitR);
            l.likeHit = D2D1::RectF(panelR - hitR * 2.0f, ctrlY - hitR, panelR, ctrlY + hitR);
            return l;
        }

        const float barY = l.rightPanel.top + ch * 0.54f;
        const float timeW = reducedSplit ? 0.0f : std::clamp((panelR - panelL) * 0.22f, 34.0f, 44.0f);
        const float barH = std::clamp(ch * 0.022f, 2.5f, 4.0f);
        l.progressTrack = D2D1::RectF(panelL, barY - barH * 0.5f, panelR - timeW - (timeW > 0.0f ? 8.0f : 0.0f), barY + barH * 0.5f);
        l.progressHit = D2D1::RectF(l.progressTrack.left - 4.0f, barY - 12.0f, l.progressTrack.right + 4.0f, barY + 12.0f);

        const float ctrlY = (l.progressTrack.bottom + l.rightPanel.bottom) * 0.5f + 1.0f;
        const float hitR = std::clamp(ch * 0.115f, 13.0f, 20.0f);
        const float centerX = (panelL + panelR) * 0.5f;
        const float spacing = std::clamp((panelR - panelL) * 0.19f, 26.0f, 46.0f);

        const bool onlyPlayAndNext = reducedSplit && gridCols == 3;
        const float playX = onlyPlayAndNext ? centerX - spacing * 0.9f : centerX;
        const float nextX = onlyPlayAndNext ? centerX + spacing * 0.9f : centerX + spacing;
        if (!reducedSplit) {
            l.repeatHit = D2D1::RectF(panelL, ctrlY - hitR, panelL + hitR * 2.0f, ctrlY + hitR);
            l.likeHit = D2D1::RectF(panelR - hitR * 2.0f, ctrlY - hitR, panelR, ctrlY + hitR);
        }
        if (!onlyPlayAndNext) {
            l.prevHit = D2D1::RectF(centerX - spacing - hitR, ctrlY - hitR, centerX - spacing + hitR, ctrlY + hitR);
        }
        l.playPauseHit = D2D1::RectF(playX - hitR, ctrlY - hitR, playX + hitR, ctrlY + hitR);
        l.nextHit = D2D1::RectF(nextX - hitR, ctrlY - hitR, nextX + hitR, ctrlY + hitR);
        return l;
    }

    if (style == MusicStyle::PanoramicDark) {
        if (gridCols == 3 && gridRows == 2) {
            const float pad = std::clamp(std::min(cw, ch) * 0.055f, 9.0f, 18.0f);
            const float artSize = std::clamp(
                std::min((cw - pad * 2.0f) * 0.62f, ch * 0.42f),
                48.0f,
                78.0f
            );
            l.art = D2D1::RectF(
                l.card.left + pad,
                l.card.top + pad,
                l.card.left + pad + artSize,
                l.card.top + pad + artSize
            );

            const float pillH = std::clamp(ch * 0.20f, 36.0f, 48.0f);
            const float pillY = l.card.bottom - pad - pillH;
            const float pillW = (cw - pad * 2.0f) * 0.78f;
            const float pillX = l.card.left + pad;
            l.playPauseHit = D2D1::RectF(
                pillX,
                pillY,
                pillX + pillW,
                pillY + pillH
            );

            l.prevHit = {};
            l.nextHit = {};
            l.progressTrack = {};
            l.progressHit = {};
            l.outputHit = D2D1::RectF(
                l.card.right - pad - std::clamp(cw * 0.18f, 36.0f, 58.0f),
                l.card.top + pad,
                l.card.right - pad,
                l.card.top + pad + std::clamp(ch * 0.22f, 42.0f, 70.0f)
            );
            return l;
        }

        const float pad = std::clamp(std::min(cw, ch) * 0.055f, 8.0f, 18.0f);
        const float artSize = std::clamp(std::min(ch - pad * 2.0f, cw * 0.42f), 48.0f, ch - pad * 2.0f);
        const float artY = l.card.top + (ch - artSize) * 0.5f;
        l.art = D2D1::RectF(l.card.left + pad, artY, l.card.left + pad + artSize, artY + artSize);

        const float panelL = l.art.right + pad;
        const float panelR = l.card.right - pad;
        const float barY = l.card.bottom - std::clamp(ch * 0.16f, 18.0f, 34.0f);
        const float timeW = std::clamp((panelR - panelL) * 0.12f, 34.0f, 48.0f);
        const float barH = std::clamp(ch * 0.018f, 3.0f, 5.0f);
        l.progressTrack = D2D1::RectF(panelL + timeW + 6.0f, barY - barH * 0.5f, panelR - timeW - 6.0f, barY + barH * 0.5f);
        l.progressHit = D2D1::RectF(l.progressTrack.left - 4.0f, barY - 12.0f, l.progressTrack.right + 4.0f, barY + 12.0f);

        const float ctrlY = l.card.top + ch * 0.62f;
        const float cx = (panelL + panelR) * 0.5f;
        const float spacing = std::clamp((panelR - panelL) * 0.22f, 30.0f, 72.0f);
        const float hitR = std::clamp(std::min(cw, ch) * 0.105f, 14.0f, 28.0f);
        l.prevHit = D2D1::RectF(cx - spacing - hitR, ctrlY - hitR, cx - spacing + hitR, ctrlY + hitR);
        l.playPauseHit = D2D1::RectF(cx - hitR, ctrlY - hitR, cx + hitR, ctrlY + hitR);
        l.nextHit = D2D1::RectF(cx + spacing - hitR, ctrlY - hitR, cx + spacing + hitR, ctrlY + hitR);

        const float topIconR = std::clamp(ch * 0.055f, 8.0f, 14.0f);
        const float topY = l.card.top + pad + topIconR;
        l.outputHit = D2D1::RectF(panelR - topIconR * 4.4f, topY - topIconR, panelR - topIconR * 2.4f, topY + topIconR);
        return l;
    }

    // ClassicDark layout
    const float padX = std::clamp(cw * 0.045f, 10.0f, 22.0f);
    const float padY = std::clamp(ch * (compact ? 0.12f : 0.095f), 8.0f, 20.0f);

    if (compact) {
        // Compact 5x1 ClassicDark: top row has [Art] [Title/Artist] [Prev Play Next], bottom row has [time ---bar--- -time].
        const float artSize = std::clamp(ch * 0.48f, 30.0f, 48.0f);
        l.art = D2D1::RectF(l.card.left + padX, l.card.top + padY, l.card.left + padX + artSize, l.card.top + padY + artSize);

        const float ctrlY = (l.art.top + l.art.bottom) * 0.5f;
        const float hitR = std::clamp(ch * 0.16f, 11.0f, 17.0f);
        const float btnSpacing = std::clamp(cw * 0.085f, 22.0f, 36.0f);
        const float nextX = l.card.right - padX - hitR;
        const float playX = nextX - btnSpacing;
        const float prevX = playX - btnSpacing;

        l.prevHit = D2D1::RectF(prevX - hitR, ctrlY - hitR, prevX + hitR, ctrlY + hitR);
        l.playPauseHit = D2D1::RectF(playX - hitR, ctrlY - hitR, playX + hitR, ctrlY + hitR);
        l.nextHit = D2D1::RectF(nextX - hitR, ctrlY - hitR, nextX + hitR, ctrlY + hitR);
        l.outputHit = {};

        const float barY = l.card.bottom - std::clamp(ch * 0.18f, 11.0f, 18.0f);
        const float timeColW = std::clamp(cw * 0.11f, 28.0f, 40.0f);
        const float barH = std::clamp(ch * 0.045f, 3.0f, 5.0f);
        l.progressTrack = D2D1::RectF(
            l.card.left + padX + timeColW + 6.0f,
            barY - barH * 0.5f,
            l.card.right - padX - timeColW - 6.0f,
            barY + barH * 0.5f
        );
        l.progressHit = D2D1::RectF(l.progressTrack.left - 4.0f, barY - 10.0f, l.progressTrack.right + 4.0f, barY + 10.0f);
        return l;
    }

    const float artSize = std::clamp(ch * 0.36f, 34.0f, 78.0f);
    l.art = D2D1::RectF(l.card.left + padX, l.card.top + padY, l.card.left + padX + artSize, l.card.top + padY + artSize);

    const float barY = l.art.bottom + std::clamp(ch * 0.12f, 10.0f, 24.0f);
    const float timeColW = std::clamp(cw * 0.13f, 30.0f, 44.0f);
    const float barH = std::clamp(ch * 0.032f, 4.0f, 6.5f);
    l.progressTrack = D2D1::RectF(
        l.card.left + padX + timeColW + 6.0f,
        barY - barH * 0.5f,
        l.card.right - padX - timeColW - 6.0f,
        barY + barH * 0.5f
    );
    l.progressHit = D2D1::RectF(l.progressTrack.left - 4.0f, barY - 12.0f, l.progressTrack.right + 4.0f, barY + 12.0f);

    const float ctrlCenterY = (l.progressTrack.bottom + l.card.bottom) * 0.5f;
    const float cx = (l.card.left + l.card.right) * 0.5f;
    const float btnSpacing = std::clamp(cw * 0.185f, 36.0f, 66.0f);
    const float hitR = std::clamp(std::min(cw, ch) * 0.12f, 16.0f, 26.0f);

    l.prevHit = D2D1::RectF(cx - btnSpacing - hitR, ctrlCenterY - hitR, cx - btnSpacing + hitR, ctrlCenterY + hitR);
    l.playPauseHit = D2D1::RectF(cx - hitR, ctrlCenterY - hitR, cx + hitR, ctrlCenterY + hitR);
    l.nextHit = D2D1::RectF(cx + btnSpacing - hitR, ctrlCenterY - hitR, cx + btnSpacing + hitR, ctrlCenterY + hitR);

    const float outR = std::clamp(std::min(cw, ch) * 0.085f, 12.0f, 19.0f);
    const float outCX = l.card.right - padX - outR * 0.65f;
    l.outputHit = D2D1::RectF(outCX - outR, ctrlCenterY - outR, outCX + outR, ctrlCenterY + outR);
    return l;
}

void MusicWidget::DrawMusicCard(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    const MediaSnapshot& media,
    ID2D1Bitmap* artBitmap,
    ID2D1Bitmap* blurredArtBitmap,
    int hoverControl,
    bool hovered,
    bool dragging,
    bool autoArrangeWarning,
    float animPhase,
    bool liked,
    bool repeatOn
) {
    if (!rt || !dwriteFactory) {
        return;
    }

    const auto layoutStyle = PlayerLayoutStyle(config);
    if (layoutStyle == MusicStyle::Solid) {
        DrawSolidPlayer(rt, dwriteFactory, bounds, media, artBitmap, hoverControl==kCtrlPlayPause, hoverControl==kCtrlSpotify, config);
        return;
    }
    const MusicLayout l = ComputeLayout(bounds, layoutStyle, config.gridCols, config.gridRows);
    const float cw = l.card.right - l.card.left;
    const float ch = l.card.bottom - l.card.top;
    if (cw < 40.0f || ch < 36.0f) {
        return;
    }
    const bool compact = IsCompactStrip(cw, ch);
    const bool portraitPanoramic =
        layoutStyle == MusicStyle::PanoramicDark &&
        config.gridCols == 3 &&
        config.gridRows == 2;
    const bool reducedSplit = layoutStyle == MusicStyle::SplitLight &&
        config.gridRows == 2 && (config.gridCols == 3 || config.gridCols == 4);
    const bool onlyPlayAndNext = reducedSplit && config.gridCols == 3;
    const bool splitLight32 = layoutStyle == MusicStyle::SplitLight &&
        config.gridCols == 3 && config.gridRows == 2;

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.GetAddressOf());

    const float radius = layoutStyle == MusicStyle::SplitLight
    ? std::clamp(std::min(cw, ch) * 0.095f, 10.0f, 16.0f)
    : (layoutStyle == MusicStyle::PanoramicDark
        ? std::clamp(std::min(cw, ch) * 0.10f, 9.0f, 18.0f)
        : std::clamp(std::min(cw, ch) * 0.145f, 12.0f, 26.0f));

    float bgAlpha = std::clamp(config.opacity, 0.25f, 0.98f);
    if (dragging) {
        bgAlpha = std::min(0.98f, bgAlpha + 0.06f);
    } else if (hovered) {
        bgAlpha = std::min(0.96f, bgAlpha + 0.03f);
    }

    const D2D1_ROUNDED_RECT cardRR = D2D1::RoundedRect(l.card, radius, radius);
    const bool solidBackdrop = config.musicStyle == MusicStyle::Solid;
    const bool useBlurredBackdrop = config.showBackground && config.blurArtBackground && blurredArtBitmap && !solidBackdrop;

    const bool lightStyle = (layoutStyle == MusicStyle::SplitLight);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush, highlightBrush, warnBrush;
    rt->CreateSolidColorBrush(
        dragging ? D2D1::ColorF(1.0f, 1.0f, 1.0f, lightStyle ? 0.55f : 0.42f)
                 : D2D1::ColorF(1.0f, 1.0f, 1.0f, hovered ? 0.22f : (lightStyle ? 0.28f : 0.10f)),
        borderBrush.GetAddressOf()
    );
    // Reproductores sin color de acento: realces neutros (blanco/gris).
    rt->CreateSolidColorBrush(
        lightStyle ? D2D1::ColorF(0.09f, 0.09f, 0.10f, 0.95f)
                   : D2D1::ColorF(0.94f, 0.94f, 0.96f, 0.95f),
        highlightBrush.GetAddressOf()
    );
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.94f), warnBrush.GetAddressOf());

    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const std::wstring titleStr = (media.hasSession && !media.title.empty()) ? media.title : L"Sin reproducción";
    const std::wstring artistStr = (media.hasSession && !media.artist.empty()) ? media.artist : L"Abre Spotify, YouTube Music...";
    const double dur = media.durationSeconds;
    const double pos = media.EstimatedPositionSeconds();
    const double frac = (dur > 0.0) ? std::clamp(pos / dur, 0.0, 1.0) : 0.0;

    if (layoutStyle == MusicStyle::SplitLight) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> panelBrush, titleBrush, subBrush, trackBg, trackFill, iconBrush, hoverPill, artBg, badgeBg, whiteBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> flatBrush, flatTitleBrush, flatSubBrush, flatControlBrush, flatIconBrush;
        const float tintAlpha = useBlurredBackdrop ? std::clamp(bgAlpha * 0.72f, 0.42f, 0.76f) : bgAlpha;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.984f, 0.980f, 0.968f, tintAlpha), panelBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.09f, 0.96f), titleBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.42f, 0.42f, 0.45f, 0.92f), subBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f), trackBg.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.10f, 0.12f, 0.88f), trackFill.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.09f, 0.09f, 0.10f, 0.95f), iconBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f), hoverPill.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.10f, 1.0f), artBg.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.60f, 0.60f, 0.62f, 0.85f), badgeBg.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.99f, 0.99f, 0.99f, 0.98f), whiteBrush.GetAddressOf());

        if (solidBackdrop) {
            const float flatR = static_cast<float>(media.artDominantRed) / 255.0f;
            const float flatG = static_cast<float>(media.artDominantGreen) / 255.0f;
            const float flatB = static_cast<float>(media.artDominantBlue) / 255.0f;
            const float luminance = flatR * 0.2126f + flatG * 0.7152f + flatB * 0.0722f;
            rt->CreateSolidColorBrush(D2D1::ColorF(flatR, flatG, flatB, bgAlpha), flatBrush.GetAddressOf());
            rt->CreateSolidColorBrush(
                luminance < 0.58f
                    ? D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f)
                    : D2D1::ColorF(0.08f, 0.08f, 0.09f, 0.96f),
                flatTitleBrush.GetAddressOf()
            );
            rt->CreateSolidColorBrush(
                luminance < 0.58f
                    ? D2D1::ColorF(0.76f, 0.76f, 0.79f, 0.92f)
                    : D2D1::ColorF(0.38f, 0.38f, 0.41f, 0.92f),
                flatSubBrush.GetAddressOf()
            );
            rt->CreateSolidColorBrush(
                luminance < 0.58f
                    ? D2D1::ColorF(0.99f, 0.99f, 0.99f, 0.98f)
                    : D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.98f),
                flatControlBrush.GetAddressOf()
            );
            rt->CreateSolidColorBrush(
                luminance < 0.58f
                    ? D2D1::ColorF(0.08f, 0.08f, 0.10f, 0.98f)
                    : D2D1::ColorF(0.99f, 0.99f, 0.99f, 0.98f),
                flatIconBrush.GetAddressOf()
            );
        }

        // Clip everything to card rounded rect
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> cardClip;
        Microsoft::WRL::ComPtr<ID2D1Layer> layer;
        bool pushedClip = false;
        if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(cardRR, cardClip.GetAddressOf())) &&
            SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
            rt->PushLayer(D2D1::LayerParameters(l.card, cardClip.Get()), layer.Get());
            pushedClip = true;
        }

        if (config.showBackground && flatBrush) {
            rt->FillRoundedRectangle(cardRR, flatBrush.Get());
        } else if (useBlurredBackdrop) {
            DrawBitmapAspectFill(rt, blurredArtBitmap, l.card);
        }

        // In 3x2 the inset artwork and captions share the full panel.
        if (config.showBackground && !flatBrush) {
            rt->FillRectangle(splitLight32 ? l.card : l.rightPanel, panelBrush.Get());
        }

        // Left album art
        if (splitLight32) {
            const float artSize = l.art.right - l.art.left;
            const float artRadius = radius * artSize / std::max(1.0f, std::min(cw, ch));
            const D2D1_ROUNDED_RECT artRR = D2D1::RoundedRect(l.art, artRadius, artRadius);
            Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> artClip;
            Microsoft::WRL::ComPtr<ID2D1Layer> artLayer;
            const bool pushedArtClip = factory &&
                SUCCEEDED(factory->CreateRoundedRectangleGeometry(artRR, artClip.GetAddressOf())) &&
                SUCCEEDED(rt->CreateLayer(artLayer.GetAddressOf()));
            if (pushedArtClip) {
                rt->PushLayer(D2D1::LayerParameters(l.art, artClip.Get()), artLayer.Get());
            }
            if (artBitmap != nullptr) {
                DrawBitmapAspectFill(rt, artBitmap, l.art);
            } else {
                rt->FillRectangle(l.art, artBg.Get());
                auto noteFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Symbol", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(ch * 0.30f, 18.0f, 36.0f), DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (noteFmt) {
                    rt->DrawText(L"♫", 1, noteFmt.Get(), l.art, whiteBrush.Get());
                }
            }
            if (pushedArtClip) {
                rt->PopLayer();
            }
        } else {
            if (artBitmap != nullptr) {
                DrawBitmapAspectFill(rt, artBitmap, l.art);
            } else {
                rt->FillRectangle(l.art, artBg.Get());
                auto noteFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Symbol", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(ch * 0.30f, 18.0f, 36.0f), DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (noteFmt) {
                    rt->DrawText(L"♫", 1, noteFmt.Get(), l.art, whiteBrush.Get());
                }
            }
        }

        if (pushedClip) {
            rt->PopLayer();
        }
        if (config.showBorder) rt->DrawRoundedRectangle(cardRR, borderBrush.Get(), dragging ? 1.5f : 1.0f);

        // Right panel typography & controls
        if (splitLight32) {
            const float pad = std::clamp(std::min(cw, ch) * 0.08f, 10.0f, 22.0f);
            const float textLeft = l.card.left + pad;
            const float textRight = l.art.right;
            const float titleSize = std::clamp(ch * 0.105f, 17.0f, 28.0f);
            const float artistSize = std::clamp(ch * 0.075f, 12.0f, 18.0f);
            const float titleTop = l.art.bottom + pad * 0.55f;
            const float artistTop = titleTop + titleSize * 1.18f;

            auto titleFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, titleSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            auto artistFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, artistSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            if (titleFmt) {
                rt->DrawText(titleStr.c_str(), static_cast<UINT32>(titleStr.size()), titleFmt.Get(),
                    D2D1::RectF(textLeft, titleTop, textRight, artistTop),
                    flatTitleBrush ? flatTitleBrush.Get() : titleBrush.Get());
            }
            if (artistFmt) {
                rt->DrawText(artistStr.c_str(), static_cast<UINT32>(artistStr.size()), artistFmt.Get(),
                    D2D1::RectF(textLeft, artistTop, textRight, artistTop + artistSize * 1.35f),
                    flatSubBrush ? flatSubBrush.Get() : subBrush.Get());
            }

            const float bx = (l.outputHit.left + l.outputHit.right) * 0.5f;
            const float by = (l.outputHit.top + l.outputHit.bottom) * 0.5f;
            if (hoverControl == kCtrlOutput) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), (l.outputHit.right - l.outputHit.left) * 0.55f, (l.outputHit.right - l.outputHit.left) * 0.55f), hoverPill.Get());
            }
            DrawSpotifyBadge(rt, factory.Get(), D2D1::Point2F(bx, by),
                std::clamp(ch * 0.075f, 12.0f, 22.0f),
                flatControlBrush ? flatControlBrush.Get() : artBg.Get(),
                flatIconBrush ? flatIconBrush.Get() : whiteBrush.Get());

            const float px = (l.playPauseHit.left + l.playPauseHit.right) * 0.5f;
            const float py = (l.playPauseHit.top + l.playPauseHit.bottom) * 0.5f;
            const float circleRadius = (l.playPauseHit.right - l.playPauseHit.left) * 0.50f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), circleRadius, circleRadius),
                flatControlBrush ? flatControlBrush.Get() : ((hoverControl == kCtrlPlayPause) ? highlightBrush.Get() : artBg.Get()));

            const float iconSz = std::clamp(ch * 0.070f, 10.0f, 16.0f);
            if (media.isPlaying) {
                const float bw = iconSz * 0.38f;
                const float bh = iconSz * 0.88f;
                const float gap = iconSz * 0.24f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px - gap - bw, py - bh, px - gap, py + bh), 2.0f, 2.0f), flatIconBrush ? flatIconBrush.Get() : whiteBrush.Get());
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px + gap, py - bh, px + gap + bw, py + bh), 2.0f, 2.0f), flatIconBrush ? flatIconBrush.Get() : whiteBrush.Get());
            } else {
                const float tw = iconSz * 0.82f;
                const float th = iconSz * 0.92f;
                DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw, py), D2D1::Point2F(px - tw * 0.62f, py - th), D2D1::Point2F(px - tw * 0.62f, py + th),
                    flatIconBrush ? flatIconBrush.Get() : whiteBrush.Get());
            }

            if (autoArrangeWarning) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.card.right - 9.0f, l.card.bottom - 9.0f), 3.2f, 3.2f), warnBrush.Get());
            }
            return;
        }

        const float padX = std::clamp((l.rightPanel.right - l.rightPanel.left) * 0.08f, 10.0f, 22.0f);
        const float padY = std::clamp(ch * 0.11f, 7.0f, 18.0f);
        const float panelL = l.rightPanel.left + padX;
        const float panelR = l.rightPanel.right - padX;
        const float textR = reducedSplit ? panelR : l.outputHit.left - 8.0f;

        const float titleSize = compact ? std::clamp(ch * 0.165f, 11.0f, 16.0f) : std::clamp(ch * 0.115f, 12.0f, 19.0f);
        const float artistSize = compact ? std::clamp(ch * 0.135f, 9.5f, 13.5f) : std::clamp(ch * 0.092f, 10.0f, 15.0f);
        auto titleFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_BOLD, titleSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        auto artistFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, artistSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        const float artistBottom = compact ? (l.playPauseHit.top - 2.0f) : (l.progressTrack.top - 4.0f);
        if (titleFmt && textR > panelL) {
            rt->DrawText(titleStr.c_str(), static_cast<UINT32>(titleStr.size()), titleFmt.Get(), D2D1::RectF(panelL, l.rightPanel.top + padY, textR, l.rightPanel.top + padY + titleSize * 1.30f), titleBrush.Get());
        }
        if (artistFmt && textR > panelL) {
            rt->DrawText(artistStr.c_str(), static_cast<UINT32>(artistStr.size()), artistFmt.Get(), D2D1::RectF(panelL, l.rightPanel.top + padY + titleSize * 1.28f, textR, artistBottom), subBrush.Get());
        }

        // Top-right badge
        if (!reducedSplit) {
            const float bx = (l.outputHit.left + l.outputHit.right) * 0.5f;
            const float by = (l.outputHit.top + l.outputHit.bottom) * 0.5f;
            if (hoverControl == kCtrlOutput) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), (l.outputHit.right - l.outputHit.left) * 0.55f, (l.outputHit.right - l.outputHit.left) * 0.55f), hoverPill.Get());
            }
            DrawSpotifyBadge(rt, factory.Get(), D2D1::Point2F(bx, by), std::clamp(ch * (compact ? 0.095f : 0.072f), 6.5f, 11.5f), (hoverControl == kCtrlOutput) ? iconBrush.Get() : badgeBg.Get(), whiteBrush.Get());
        }

        // Progress bar + right-aligned elapsed time (time hidden in reduced and compact layouts)
        if (!compact) {
            const float barH = l.progressTrack.bottom - l.progressTrack.top;
            const float trackR = barH * 0.5f;
            rt->FillRoundedRectangle(D2D1::RoundedRect(l.progressTrack, trackR, trackR), trackBg.Get());

            const float dotX = l.progressTrack.left + (l.progressTrack.right - l.progressTrack.left) * static_cast<float>(frac);
            if (frac > 0.0) {
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(l.progressTrack.left, l.progressTrack.top, std::max(l.progressTrack.left + barH, dotX), l.progressTrack.bottom), trackR, trackR),
                    (hoverControl == kCtrlSeek) ? highlightBrush.Get() : trackFill.Get()
                );
            }
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, (l.progressTrack.top + l.progressTrack.bottom) * 0.5f), barH * 0.72f, barH * 0.72f), (hoverControl == kCtrlSeek) ? highlightBrush.Get() : trackFill.Get());

            if (!reducedSplit) {
                const std::wstring timeStr = (dur > 0.0) ? FormatSeconds(pos, false, true) : L"00:00";
                auto timeFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(ch * 0.074f, 9.0f, 12.5f), DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                const float barCY = (l.progressTrack.top + l.progressTrack.bottom) * 0.5f;
                if (timeFmt) {
                    rt->DrawText(timeStr.c_str(), static_cast<UINT32>(timeStr.size()), timeFmt.Get(), D2D1::RectF(l.progressTrack.right + 4.0f, barCY - 10.0f, panelR, barCY + 10.0f), subBrush.Get());
                }
            }
        }

        // Bottom controls
        auto drawHoverCircle = [&](const D2D1_RECT_F& hit, int id) {
            if (hoverControl == id) {
                const float mx = (hit.left + hit.right) * 0.5f;
                const float my = (hit.top + hit.bottom) * 0.5f;
                const float rad = (hit.right - hit.left) * 0.46f;
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), rad, rad), hoverPill.Get());
            }
        };

        const float iconSz = std::clamp(ch * (compact ? 0.092f : 0.072f), 7.0f, 12.0f);

        if (!reducedSplit) {
            drawHoverCircle(l.repeatHit, kCtrlRepeat);
            DrawRepeatIcon(rt, factory.Get(), D2D1::Point2F((l.repeatHit.left + l.repeatHit.right) * 0.5f, (l.repeatHit.top + l.repeatHit.bottom) * 0.5f), iconSz * 1.15f, repeatOn ? highlightBrush.Get() : iconBrush.Get());
        }

        if (!onlyPlayAndNext) {
            drawHoverCircle(l.prevHit, kCtrlPrev);
            const float px = (l.prevHit.left + l.prevHit.right) * 0.5f;
            const float py = (l.prevHit.top + l.prevHit.bottom) * 0.5f;
            const float tw = iconSz * 0.85f;
            const float th = iconSz * 0.68f;
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(px - tw * 1.0f, py), D2D1::Point2F(px - tw * 0.08f, py - th), D2D1::Point2F(px - tw * 0.08f, py + th), iconBrush.Get());
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(px - tw * 0.05f, py), D2D1::Point2F(px + tw * 0.90f, py - th), D2D1::Point2F(px + tw * 0.90f, py + th), iconBrush.Get());
        }

        drawHoverCircle(l.playPauseHit, kCtrlPlayPause);
        {
            const float px = (l.playPauseHit.left + l.playPauseHit.right) * 0.5f;
            const float py = (l.playPauseHit.top + l.playPauseHit.bottom) * 0.5f;
            if (media.isPlaying) {
                const float bw = iconSz * 0.38f;
                const float bh = iconSz * 0.88f;
                const float gap = iconSz * 0.24f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px - gap - bw, py - bh, px - gap, py + bh), 2.0f, 2.0f), iconBrush.Get());
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px + gap, py - bh, px + gap + bw, py + bh), 2.0f, 2.0f), iconBrush.Get());
            } else {
                const float tw = iconSz * 0.82f;
                const float th = iconSz * 0.92f;
                DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw, py), D2D1::Point2F(px - tw * 0.62f, py - th), D2D1::Point2F(px - tw * 0.62f, py + th), iconBrush.Get());
            }
        }

        drawHoverCircle(l.nextHit, kCtrlNext);
        {
            const float px = (l.nextHit.left + l.nextHit.right) * 0.5f;
            const float py = (l.nextHit.top + l.nextHit.bottom) * 0.5f;
            const float tw = iconSz * 0.85f;
            const float th = iconSz * 0.68f;
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw * 0.05f, py), D2D1::Point2F(px - tw * 0.90f, py - th), D2D1::Point2F(px - tw * 0.90f, py + th), iconBrush.Get());
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw * 1.0f, py), D2D1::Point2F(px + tw * 0.08f, py - th), D2D1::Point2F(px + tw * 0.08f, py + th), iconBrush.Get());
        }

        if (!reducedSplit) {
            drawHoverCircle(l.likeHit, kCtrlLike);
            DrawHeartIcon(rt, factory.Get(), D2D1::Point2F((l.likeHit.left + l.likeHit.right) * 0.5f, (l.likeHit.top + l.likeHit.bottom) * 0.5f), iconSz * 1.25f, liked ? highlightBrush.Get() : iconBrush.Get(), liked);
        }

        if (autoArrangeWarning) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.card.right - 9.0f, l.card.bottom - 9.0f), 3.2f, 3.2f), warnBrush.Get());
        }
        return;
    }

    if (layoutStyle == MusicStyle::PanoramicDark) {
        if (portraitPanoramic) {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, titleBrush, subBrush, artBg, pillBrush, iconBrush;
            const float darkTintAlpha = useBlurredBackdrop ? std::clamp(bgAlpha * 0.58f, 0.30f, 0.66f) : bgAlpha;
            rt->CreateSolidColorBrush(D2D1::ColorF(0.082f, 0.082f, 0.088f, darkTintAlpha), bgBrush.GetAddressOf());
            rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.98f, 0.99f, 1.0f), titleBrush.GetAddressOf());
            rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.62f, 0.66f, 1.0f), subBrush.GetAddressOf());
            rt->CreateSolidColorBrush(D2D1::ColorF(0.16f, 0.16f, 0.18f, 1.0f), artBg.GetAddressOf());
            rt->CreateSolidColorBrush(D2D1::ColorF(0.25f, 0.27f, 0.31f, 0.34f), pillBrush.GetAddressOf());
            rt->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.96f, 0.98f, 1.0f), iconBrush.GetAddressOf());

            if (useBlurredBackdrop) {
                Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> cardClip;
                Microsoft::WRL::ComPtr<ID2D1Layer> layer;
                if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(cardRR, cardClip.GetAddressOf())) &&
                    SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
                    rt->PushLayer(D2D1::LayerParameters(l.card, cardClip.Get()), layer.Get());
                    DrawBitmapAspectFill(rt, blurredArtBitmap, l.card);
                    rt->FillRectangle(l.card, bgBrush.Get());
                    rt->PopLayer();
                } else {
                    if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
                }
            } else {
                if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
            }
            if (config.showBorder) rt->DrawRoundedRectangle(cardRR, borderBrush.Get(), dragging ? 1.5f : 1.0f);

            const float artRadius = std::clamp((l.art.right - l.art.left) * 0.08f, 10.0f, 18.0f);
            const D2D1_ROUNDED_RECT artRR = D2D1::RoundedRect(l.art, artRadius, artRadius);
            if (artBitmap) {
                Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
                Microsoft::WRL::ComPtr<ID2D1Layer> layer;
                if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(artRR, clipGeom.GetAddressOf())) &&
                    SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
                    rt->PushLayer(D2D1::LayerParameters(l.art, clipGeom.Get()), layer.Get());
                    DrawBitmapAspectFill(rt, artBitmap, l.art);
                    rt->PopLayer();
                }
            } else {
                rt->FillRoundedRectangle(artRR, artBg.Get());
                auto noteFmt = CreateTrimmedTextFormat(
                    dwriteFactory,
                    L"Segoe UI Symbol",
                    DWRITE_FONT_WEIGHT_REGULAR,
                    std::clamp((l.art.right - l.art.left) * 0.28f, 20.0f, 44.0f),
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
                if (noteFmt) rt->DrawText(L"♫", 1, noteFmt.Get(), l.art, subBrush.Get());
            }
            rt->DrawRoundedRectangle(artRR, borderBrush.Get(), 0.8f);

            const float noteSize = std::clamp(std::min(cw, ch) * 0.105f, 24.0f, 42.0f);
            auto noteFmt = CreateTrimmedTextFormat(
                dwriteFactory,
                L"Segoe UI Symbol",
                DWRITE_FONT_WEIGHT_REGULAR,
                noteSize,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            if (noteFmt) {
                rt->DrawText(L"♫", 1, noteFmt.Get(), l.outputHit, iconBrush.Get());
            }

            const float pad = std::clamp(std::min(cw, ch) * 0.055f, 9.0f, 18.0f);
            const float titleSize = std::clamp(ch * 0.078f, 14.0f, 24.0f);
            const float artistSize = std::clamp(ch * 0.066f, 12.0f, 20.0f);
            auto titleFmt = CreateTrimmedTextFormat(
                dwriteFactory,
                L"Segoe UI Variable Display",
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                titleSize,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_FAR
            );
            auto artistFmt = CreateTrimmedTextFormat(
                dwriteFactory,
                L"Segoe UI",
                DWRITE_FONT_WEIGHT_REGULAR,
                artistSize,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR
            );
            const float textTop = l.art.bottom + std::clamp(ch * 0.035f, 8.0f, 16.0f);
            const float textBottom = l.playPauseHit.top - std::clamp(ch * 0.025f, 6.0f, 12.0f);
            if (titleFmt) {
                rt->DrawText(
                    titleStr.c_str(),
                    static_cast<UINT32>(titleStr.size()),
                    titleFmt.Get(),
                    D2D1::RectF(l.card.left + pad, textTop, l.card.right - pad, textTop + titleSize * 1.12f),
                    titleBrush.Get()
                );
            }
            if (artistFmt) {
                rt->DrawText(
                    artistStr.c_str(),
                    static_cast<UINT32>(artistStr.size()),
                    artistFmt.Get(),
                    D2D1::RectF(l.card.left + pad, textTop + titleSize * 1.05f, l.card.right - pad, textBottom),
                    subBrush.Get()
                );
            }

            const float pillRadius = (l.playPauseHit.bottom - l.playPauseHit.top) * 0.5f;
            rt->FillRoundedRectangle(D2D1::RoundedRect(l.playPauseHit, pillRadius, pillRadius), pillBrush.Get());

            const float cx = (l.playPauseHit.left + l.playPauseHit.right) * 0.5f;
            const float cy = (l.playPauseHit.top + l.playPauseHit.bottom) * 0.5f;
            const float iconSize = std::clamp(ch * 0.050f, 8.0f, 14.0f);
            const float iconX = cx - iconSize * 1.45f;
            if (media.isPlaying) {
                const float barW = iconSize * 0.32f;
                const float barH = iconSize * 0.95f;
                const float gap = iconSize * 0.32f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(iconX - gap - barW, cy - barH, iconX - gap, cy + barH), 2.0f, 2.0f), iconBrush.Get());
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(iconX + gap, cy - barH, iconX + gap + barW, cy + barH), 2.0f, 2.0f), iconBrush.Get());
            } else {
                DrawTriangle(
                    rt,
                    factory.Get(),
                    D2D1::Point2F(iconX + iconSize * 0.78f, cy),
                    D2D1::Point2F(iconX - iconSize * 0.58f, cy - iconSize),
                    D2D1::Point2F(iconX - iconSize * 0.58f, cy + iconSize),
                    iconBrush.Get()
                );
            }

            const wchar_t* pillText = media.isPlaying ? L"Pause" : L"Play";
            auto pillFmt = CreateTrimmedTextFormat(
                dwriteFactory,
                L"Segoe UI Variable Display",
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                std::clamp(ch * 0.070f, 15.0f, 23.0f),
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            if (pillFmt) {
                rt->DrawText(
                    pillText,
                    static_cast<UINT32>(std::wcslen(pillText)),
                    pillFmt.Get(),
                    D2D1::RectF(iconX + iconSize * 1.35f, l.playPauseHit.top, l.playPauseHit.right - pad, l.playPauseHit.bottom),
                    titleBrush.Get()
                );
            }

            if (hoverControl == kCtrlPlayPause) {
                rt->DrawRoundedRectangle(D2D1::RoundedRect(l.playPauseHit, pillRadius, pillRadius), borderBrush.Get(), 1.2f);
            }

            if (autoArrangeWarning) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.card.right - 9.0f, l.card.bottom - 9.0f), 3.2f, 3.2f), warnBrush.Get());
            }
            return;
        }

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, titleBrush, subBrush, trackBg, trackFill, iconBrush, hoverPill, artBg;
        const float darkTintAlpha = useBlurredBackdrop ? std::clamp(bgAlpha * 0.58f, 0.30f, 0.66f) : bgAlpha;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.082f, 0.082f, 0.088f, darkTintAlpha), bgBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f), titleBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.62f, 0.66f, 0.92f), subBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.24f), trackBg.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.96f), trackFill.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.98f), iconBrush.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.11f), hoverPill.GetAddressOf());
        rt->CreateSolidColorBrush(D2D1::ColorF(0.14f, 0.14f, 0.16f, 1.0f), artBg.GetAddressOf());

        if (useBlurredBackdrop && blurredArtBitmap) {
            Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> cardClip;
            Microsoft::WRL::ComPtr<ID2D1Layer> layer;
            if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(cardRR, cardClip.GetAddressOf())) &&
                SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
                rt->PushLayer(D2D1::LayerParameters(l.card, cardClip.Get()), layer.Get());
                DrawBitmapAspectFill(rt, blurredArtBitmap, l.card);
                rt->FillRectangle(l.card, bgBrush.Get());
                rt->PopLayer();
            } else {
                if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
            }
        } else {
            if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
        }
        if (config.showBorder) rt->DrawRoundedRectangle(cardRR, borderBrush.Get(), dragging ? 1.5f : 1.0f);

        const float artRadius = std::clamp((l.art.right - l.art.left) * 0.055f, 5.0f, 10.0f);
        const D2D1_ROUNDED_RECT artRR = D2D1::RoundedRect(l.art, artRadius, artRadius);
        if (artBitmap) {
            Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
            Microsoft::WRL::ComPtr<ID2D1Layer> layer;
            if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(artRR, clipGeom.GetAddressOf())) &&
                SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
                rt->PushLayer(D2D1::LayerParameters(l.art, clipGeom.Get()), layer.Get());
                DrawBitmapAspectFill(rt, artBitmap, l.art);
                rt->PopLayer();
            }
        } else {
            rt->FillRoundedRectangle(artRR, artBg.Get());
            auto noteFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Symbol", DWRITE_FONT_WEIGHT_REGULAR, std::clamp((l.art.right-l.art.left) * 0.30f, 14.0f, 28.0f), DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (noteFmt) rt->DrawText(L"♫", 1, noteFmt.Get(), l.art, subBrush.Get());
        }
        rt->DrawRoundedRectangle(artRR, borderBrush.Get(), 0.8f);

        const float panelL = l.art.right + std::clamp(cw * 0.055f, 8.0f, 18.0f);
        const float panelR = l.card.right - std::clamp(cw * 0.045f, 8.0f, 16.0f);
        const float titleSize = std::clamp(ch * 0.105f, 12.0f, 22.0f);
        const float artistSize = std::clamp(ch * 0.075f, 9.5f, 15.0f);
        auto titleFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, titleSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto artistFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, artistSize, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (titleFmt) rt->DrawText(titleStr.c_str(), static_cast<UINT32>(titleStr.size()), titleFmt.Get(), D2D1::RectF(panelL, l.card.top + ch * 0.12f, panelR, l.card.top + ch * 0.33f), titleBrush.Get());
        if (artistFmt) rt->DrawText(artistStr.c_str(), static_cast<UINT32>(artistStr.size()), artistFmt.Get(), D2D1::RectF(panelL, l.card.top + ch * 0.31f, panelR, l.card.top + ch * 0.43f), subBrush.Get());

        const float barCY = (l.progressTrack.top + l.progressTrack.bottom) * 0.5f;
        const float barH = l.progressTrack.bottom - l.progressTrack.top;
        rt->FillRoundedRectangle(D2D1::RoundedRect(l.progressTrack, barH * 0.5f, barH * 0.5f), trackBg.Get());
        if (frac > 0.0) {
            const float fillX = l.progressTrack.left + (l.progressTrack.right - l.progressTrack.left) * static_cast<float>(frac);
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(l.progressTrack.left, l.progressTrack.top, std::max(l.progressTrack.left + barH, fillX), l.progressTrack.bottom), barH * 0.5f, barH * 0.5f), trackFill.Get());
        }
        auto timeFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(ch * 0.068f, 9.0f, 12.0f), DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto remainFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(ch * 0.068f, 9.0f, 12.0f), DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (timeFmt) rt->DrawText(FormatSeconds(pos, false).c_str(), static_cast<UINT32>(FormatSeconds(pos, false).size()), timeFmt.Get(), D2D1::RectF(panelL, barCY - 10.0f, l.progressTrack.left - 3.0f, barCY + 10.0f), subBrush.Get());
        if (remainFmt) rt->DrawText(FormatSeconds(std::max(0.0, dur - pos), true).c_str(), static_cast<UINT32>(FormatSeconds(std::max(0.0, dur - pos), true).size()), remainFmt.Get(), D2D1::RectF(l.progressTrack.right + 4.0f, barCY - 10.0f, panelR, barCY + 10.0f), subBrush.Get());

        auto drawHoverCircle = [&](const D2D1_RECT_F& hit, int id) {
            if (hoverControl == id) {
                const float mx = (hit.left + hit.right) * 0.5f;
                const float my = (hit.top + hit.bottom) * 0.5f;
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), (hit.right-hit.left)*0.48f, (hit.right-hit.left)*0.48f), hoverPill.Get());
            }
        };
        const float iconSize = std::clamp(std::min(cw, ch) * 0.075f, 9.0f, 16.0f);
        drawHoverCircle(l.prevHit, kCtrlPrev);
        drawHoverCircle(l.playPauseHit, kCtrlPlayPause);
        drawHoverCircle(l.nextHit, kCtrlNext);
        const float px = (l.prevHit.left+l.prevHit.right)*0.5f;
        const float py = (l.prevHit.top+l.prevHit.bottom)*0.5f;
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px-iconSize*0.9f, py), D2D1::Point2F(px-iconSize*0.05f, py-iconSize*0.68f), D2D1::Point2F(px-iconSize*0.05f, py+iconSize*0.68f), iconBrush.Get());
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px-iconSize*0.02f, py), D2D1::Point2F(px+iconSize*0.88f, py-iconSize*0.68f), D2D1::Point2F(px+iconSize*0.88f, py+iconSize*0.68f), iconBrush.Get());
        const float pxc = (l.playPauseHit.left+l.playPauseHit.right)*0.5f;
        const float pyc = (l.playPauseHit.top+l.playPauseHit.bottom)*0.5f;
        if (media.isPlaying) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pxc-iconSize*0.28f-iconSize*0.42f, pyc-iconSize*0.92f, pxc-iconSize*0.28f, pyc+iconSize*0.92f), 2.0f, 2.0f), iconBrush.Get());
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pxc+iconSize*0.28f, pyc-iconSize*0.92f, pxc+iconSize*0.28f+iconSize*0.42f, pyc+iconSize*0.92f), 2.0f, 2.0f), iconBrush.Get());
        } else {
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(pxc+iconSize*0.85f, pyc), D2D1::Point2F(pxc-iconSize*0.55f, pyc-iconSize*0.96f), D2D1::Point2F(pxc-iconSize*0.55f, pyc+iconSize*0.96f), iconBrush.Get());
        }
        const float nx = (l.nextHit.left+l.nextHit.right)*0.5f;
        const float ny = (l.nextHit.top+l.nextHit.bottom)*0.5f;
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(nx+iconSize*0.05f, ny), D2D1::Point2F(nx-iconSize*0.90f, ny-iconSize*0.68f), D2D1::Point2F(nx-iconSize*0.90f, ny+iconSize*0.68f), iconBrush.Get());
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(nx+iconSize*1.02f, ny), D2D1::Point2F(nx+iconSize*0.08f, ny-iconSize*0.68f), D2D1::Point2F(nx+iconSize*0.08f, ny+iconSize*0.68f), iconBrush.Get());

        if (autoArrangeWarning) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.card.right-9.0f,l.card.bottom-9.0f),3.2f,3.2f),warnBrush.Get());
        return;
    }

    // ClassicDark style
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, titleBrush, subBrush, timeBrush, trackBg, trackFill, iconBrush, hoverPill, artBg;
    const float darkTintAlpha = useBlurredBackdrop ? std::clamp(bgAlpha * 0.58f, 0.30f, 0.66f) : bgAlpha;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.082f, 0.082f, 0.088f, darkTintAlpha), bgBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.95f, 0.96f, 0.98f), titleBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.66f, 0.66f, 0.70f, 0.92f), subBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.70f, 0.74f, 0.92f), timeBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f), trackBg.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.84f, 0.84f, 0.86f, 0.95f), trackFill.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.94f, 0.94f, 0.96f, 0.98f), iconBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.13f), hoverPill.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.16f, 0.16f, 0.18f, 1.0f), artBg.GetAddressOf());

    if (useBlurredBackdrop) {
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> cardClip;
        Microsoft::WRL::ComPtr<ID2D1Layer> layer;
        if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(cardRR, cardClip.GetAddressOf())) &&
            SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
            rt->PushLayer(D2D1::LayerParameters(l.card, cardClip.Get()), layer.Get());
            DrawBitmapAspectFill(rt, blurredArtBitmap, l.card);
            rt->FillRectangle(l.card, bgBrush.Get());
            rt->PopLayer();
        } else {
            if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
        }
    } else {
        if (config.showBackground) rt->FillRoundedRectangle(cardRR, bgBrush.Get());
    }
    if (config.showBorder) rt->DrawRoundedRectangle(cardRR, borderBrush.Get(), dragging ? 1.5f : 1.0f);

    // Album art thumbnail
    const float artSize = l.art.right - l.art.left;
    const float artRadius = std::clamp(artSize * 0.16f, 5.0f, 12.0f);
    const D2D1_ROUNDED_RECT artRR = D2D1::RoundedRect(l.art, artRadius, artRadius);
    if (artBitmap != nullptr) {
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
        Microsoft::WRL::ComPtr<ID2D1Layer> layer;
        if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(artRR, clipGeom.GetAddressOf())) &&
            SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
            rt->PushLayer(D2D1::LayerParameters(l.art, clipGeom.Get()), layer.Get());
            DrawBitmapAspectFill(rt, artBitmap, l.art);
            rt->PopLayer();
        }
    } else {
        rt->FillRoundedRectangle(artRR, artBg.Get());
        auto noteFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Symbol", DWRITE_FONT_WEIGHT_REGULAR, std::clamp(artSize * 0.44f, 14.0f, 28.0f), DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (noteFmt) {
            rt->DrawText(L"♫", 1, noteFmt.Get(), l.art, subBrush.Get());
        }
    }
    rt->DrawRoundedRectangle(artRR, borderBrush.Get(), 0.7f);

    // Title & Artist
    const float eqReserve = compact ? 0.0f : std::clamp(cw * 0.14f, 24.0f, 40.0f);
    const float textL = l.art.right + std::clamp(cw * 0.038f, 8.0f, 14.0f);
    const float textR = compact
        ? (l.prevHit.left - 8.0f)
        : (l.card.right - std::clamp(cw * 0.055f, 10.0f, 22.0f) - eqReserve);
    const float artCY = (l.art.top + l.art.bottom) * 0.5f;

    const float titleSize = compact ? std::clamp(ch * 0.165f, 11.0f, 16.5f) : std::clamp(ch * 0.102f, 11.0f, 19.0f);
    const float artistSize = compact ? std::clamp(ch * 0.140f, 9.5f, 14.0f) : std::clamp(ch * 0.090f, 10.0f, 17.0f);
    auto titleFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, titleSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_FAR);
    auto artistFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, artistSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

    if (titleFmt && textR > textL) {
        rt->DrawText(titleStr.c_str(), static_cast<UINT32>(titleStr.size()), titleFmt.Get(), D2D1::RectF(textL, l.art.top, textR, artCY + 1.0f), titleBrush.Get());
    }
    if (artistFmt && textR > textL) {
        rt->DrawText(artistStr.c_str(), static_cast<UINT32>(artistStr.size()), artistFmt.Get(), D2D1::RectF(textL, artCY + 2.0f, textR, l.art.bottom), subBrush.Get());
    }

    // 5 subtle dots/bars (only in non-compact mode where top-right isn't occupied by transport controls)
    if (!compact) {
        const float eqR = l.card.right - std::clamp(cw * 0.055f, 10.0f, 22.0f);
        const float eqSpacing = std::clamp(cw * 0.017f, 4.0f, 6.0f);
        const float eqBaseW = std::clamp(cw * 0.0085f, 2.0f, 2.8f);
        for (int i = 0; i < 5; ++i) {
            const float dx = eqR - static_cast<float>(4 - i) * eqSpacing;
            float barH = eqBaseW;
            if (media.isPlaying) {
                const float wave = 0.5f + 0.5f * std::sin(animPhase + static_cast<float>(i) * 1.15f);
                barH = eqBaseW + wave * std::clamp(artSize * 0.16f, 4.0f, 10.0f);
            }
            const D2D1_ROUNDED_RECT dotRR = D2D1::RoundedRect(
                D2D1::RectF(dx - eqBaseW * 0.5f, artCY - barH * 0.5f, dx + eqBaseW * 0.5f, artCY + barH * 0.5f),
                eqBaseW * 0.5f, eqBaseW * 0.5f
            );
            rt->FillRoundedRectangle(dotRR, media.isPlaying ? highlightBrush.Get() : subBrush.Get());
        }
    }

    // Elapsed, Progress Bar, Remaining
    const std::wstring elapsedStr = (dur > 0.0) ? FormatSeconds(pos, false) : L"0:00";
    const std::wstring remainStr = (dur > 0.0) ? FormatSeconds(std::max(0.0, dur - pos), true) : L"-0:00";

    const float timeFontSize = compact ? std::clamp(ch * 0.125f, 8.5f, 12.0f) : std::clamp(ch * 0.068f, 8.5f, 13.0f);
    auto leftTimeFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, timeFontSize, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    auto rightTimeFmt = CreateTrimmedTextFormat(dwriteFactory, L"Segoe UI", DWRITE_FONT_WEIGHT_REGULAR, timeFontSize, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    const float barCY = (l.progressTrack.top + l.progressTrack.bottom) * 0.5f;
    const float padX = std::clamp(cw * (compact ? 0.045f : 0.055f), 10.0f, 22.0f);

    if (leftTimeFmt) {
        rt->DrawText(elapsedStr.c_str(), static_cast<UINT32>(elapsedStr.size()), leftTimeFmt.Get(), D2D1::RectF(l.card.left + padX, barCY - 10.0f, l.progressTrack.left - 4.0f, barCY + 10.0f), timeBrush.Get());
    }
    if (rightTimeFmt) {
        rt->DrawText(remainStr.c_str(), static_cast<UINT32>(remainStr.size()), rightTimeFmt.Get(), D2D1::RectF(l.progressTrack.right + 4.0f, barCY - 10.0f, l.card.right - padX, barCY + 10.0f), timeBrush.Get());
    }

    const float barH = l.progressTrack.bottom - l.progressTrack.top;
    const float trackR = barH * 0.5f;
    rt->FillRoundedRectangle(D2D1::RoundedRect(l.progressTrack, trackR, trackR), trackBg.Get());

    if (frac > 0.0) {
        const float fillX = l.progressTrack.left + (l.progressTrack.right - l.progressTrack.left) * static_cast<float>(frac);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(l.progressTrack.left, l.progressTrack.top, std::max(l.progressTrack.left + barH, fillX), l.progressTrack.bottom), trackR, trackR),
            (hoverControl == kCtrlSeek) ? highlightBrush.Get() : trackFill.Get()
        );
    }

    // Transport controls
    auto drawHoverCircle = [&](const D2D1_RECT_F& hit, int id) {
        if (hoverControl == id) {
            const float mx = (hit.left + hit.right) * 0.5f;
            const float my = (hit.top + hit.bottom) * 0.5f;
            const float rad = (hit.right - hit.left) * 0.48f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), rad, rad), hoverPill.Get());
        }
    };

    const float iconSize = compact
        ? std::clamp(ch * 0.12f, 8.0f, 12.5f)
        : std::clamp(std::min(cw, ch) * 0.088f, 9.0f, 15.5f);

    drawHoverCircle(l.prevHit, kCtrlPrev);
    {
        const float px = (l.prevHit.left + l.prevHit.right) * 0.5f;
        const float py = (l.prevHit.top + l.prevHit.bottom) * 0.5f;
        const float tw = iconSize * 0.88f;
        const float th = iconSize * 0.70f;
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px - tw * 1.05f, py), D2D1::Point2F(px - tw * 0.08f, py - th), D2D1::Point2F(px - tw * 0.08f, py + th), iconBrush.Get());
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px - tw * 0.05f, py), D2D1::Point2F(px + tw * 0.92f, py - th), D2D1::Point2F(px + tw * 0.92f, py + th), iconBrush.Get());
    }

    drawHoverCircle(l.playPauseHit, kCtrlPlayPause);
    {
        const float px = (l.playPauseHit.left + l.playPauseHit.right) * 0.5f;
        const float py = (l.playPauseHit.top + l.playPauseHit.bottom) * 0.5f;
        if (media.isPlaying) {
            const float bw = iconSize * 0.42f;
            const float bh = iconSize * 0.92f;
            const float gap = iconSize * 0.24f;
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px - gap - bw, py - bh, px - gap, py + bh), 2.5f, 2.5f), iconBrush.Get());
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(px + gap, py - bh, px + gap + bw, py + bh), 2.5f, 2.5f), iconBrush.Get());
        } else {
            const float tw = iconSize * 0.85f;
            const float th = iconSize * 0.96f;
            DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw, py), D2D1::Point2F(px - tw * 0.65f, py - th), D2D1::Point2F(px - tw * 0.65f, py + th), iconBrush.Get());
        }
    }

    drawHoverCircle(l.nextHit, kCtrlNext);
    {
        const float px = (l.nextHit.left + l.nextHit.right) * 0.5f;
        const float py = (l.nextHit.top + l.nextHit.bottom) * 0.5f;
        const float tw = iconSize * 0.88f;
        const float th = iconSize * 0.70f;
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw * 0.05f, py), D2D1::Point2F(px - tw * 0.92f, py - th), D2D1::Point2F(px - tw * 0.92f, py + th), iconBrush.Get());
        DrawTriangle(rt, factory.Get(), D2D1::Point2F(px + tw * 1.05f, py), D2D1::Point2F(px + tw * 0.08f, py - th), D2D1::Point2F(px + tw * 0.08f, py + th), iconBrush.Get());
    }

    if (!compact) {
        drawHoverCircle(l.outputHit, kCtrlOutput);
        const float ox = (l.outputHit.left + l.outputHit.right) * 0.5f;
        const float oy = (l.outputHit.top + l.outputHit.bottom) * 0.5f;
        DrawAirPlayIcon(rt, factory.Get(), D2D1::Point2F(ox, oy), std::clamp(std::min(cw, ch) * 0.062f, 8.0f, 12.0f), hoverControl == kCtrlOutput ? titleBrush.Get() : subBrush.Get());
    }

    if (autoArrangeWarning) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(l.card.right - 9.0f, l.card.bottom - 9.0f), 3.2f, 3.2f), warnBrush.Get());
    }
}

void MusicWidget::StartMusicTimer() const noexcept {
    if (hwnd() != nullptr) {
        ::SetTimer(hwnd(), kMusicTimerId, 250, nullptr);
    }
}

void MusicWidget::StopMusicTimer() const noexcept {
    if (hwnd() != nullptr) {
        ::KillTimer(hwnd(), kMusicTimerId);
    }
}

void MusicWidget::SetConfig(const ClockConfig& next, bool redraw) {
    config_ = next;
    if (redraw) {
        Render();
    }
}

void MusicWidget::SetStatusInfo(ClockStatusInfo info) {
    const bool warnChanged = (status_.autoArrangeEnabled != info.autoArrangeEnabled);
    status_ = std::move(info);
    if (warnChanged) {
        Render();
    }
}

void MusicWidget::NotifyConfigChanged() {
    if (onConfigChanged_) {
        onConfigChanged_(config_);
    }
}

void MusicWidget::OnDeviceResourcesDiscarded() {
    artBitmap_.Reset();
    blurredArtBitmap_.Reset();
    cachedArtVersion_ = 0;
}

void MusicWidget::SyncArtBitmap(ID2D1RenderTarget* rt, const MediaSnapshot& meta) {
    if (meta.artVersion == cachedArtVersion_ || !mediaMonitor_) {
        return;
    }

    cachedArtVersion_ = meta.artVersion;
    artBitmap_.Reset();
    blurredArtBitmap_.Reset();

    const MediaSnapshot full = mediaMonitor_->GetSnapshot();
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );

    if (full.artWidth > 0 && full.artHeight > 0 && !full.artBgra.empty()) {
        rt->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(full.artWidth), static_cast<UINT32>(full.artHeight)),
            full.artBgra.data(),
            static_cast<UINT32>(full.artWidth * 4),
            props,
            artBitmap_.ReleaseAndGetAddressOf()
        );
    }

    if (full.blurredWidth > 0 && full.blurredHeight > 0 && !full.blurredBgra.empty()) {
        rt->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(full.blurredWidth), static_cast<UINT32>(full.blurredHeight)),
            full.blurredBgra.data(),
            static_cast<UINT32>(full.blurredWidth * 4),
            props,
            blurredArtBitmap_.ReleaseAndGetAddressOf()
        );
    }
}

void MusicWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    const MediaSnapshot meta = mediaMonitor_ ? mediaMonitor_->GetMetadataSnapshot() : MediaSnapshot{};
    SyncArtBitmap(rt, meta);

    DrawMusicCard(
        rt,
        dwriteFactory(),
        D2D1::RectF(0.0f, 0.0f, width, height),
        config_,
        meta,
        artBitmap_.Get(),
        blurredArtBitmap_.Get(),
        hoverControl_,
        isHovered(),
        isDragging(),
        status_.autoArrangeEnabled,
        animPhase_,
        liked_,
        repeatOn_
    );
}

int MusicWidget::HitTestControl(POINT clientPt) const noexcept {
    if (PlayerLayoutStyle(config_) == MusicStyle::Solid) {
        SolidLayout l(D2D1::RectF(0,0,float(width()),float(height())));
        auto nearButton=[&](D2D1_POINT_2F center,float radius) {
            return std::hypot(clientPt.x-center.x,clientPt.y-center.y)<=radius*l.s;
        };
        if (clientPt.y>=l.split || nearButton(l.badge,.09f)) return kCtrlSpotify;
        return nearButton(l.play,.15f) ? kCtrlPlayPause : kCtrlNone;
    }
    const MusicLayout l = ComputeLayout(
        D2D1::RectF(0.0f, 0.0f, static_cast<float>(width()), static_cast<float>(height())),
        PlayerLayoutStyle(config_),
        config_.gridCols,
        config_.gridRows
    );
    const float x = static_cast<float>(clientPt.x);
    const float y = static_cast<float>(clientPt.y);

    if (PtInRectF(l.playPauseHit, x, y)) return kCtrlPlayPause;
    if (PtInRectF(l.prevHit, x, y))      return kCtrlPrev;
    if (PtInRectF(l.nextHit, x, y))      return kCtrlNext;
    if (PtInRectF(l.progressHit, x, y))  return kCtrlSeek;
    if (PtInRectF(l.outputHit, x, y))    return kCtrlOutput;
    if (PlayerLayoutStyle(config_) == MusicStyle::SplitLight) {
        if (PtInRectF(l.repeatHit, x, y)) return kCtrlRepeat;
        if (PtInRectF(l.likeHit, x, y))   return kCtrlLike;
    }
    return kCtrlNone;
}

void MusicWidget::OnPointerMove(POINT clientPt) {
    const int hit = HitTestControl(clientPt);
    if (hit != hoverControl_) {
        hoverControl_ = hit;
        ::SetCursor(::LoadCursorW(nullptr, hit != kCtrlNone ? IDC_HAND : IDC_ARROW));
        Render();
    }
}

void MusicWidget::OnHoverChanged(bool hovered) {
    if (!hovered && hoverControl_ != kCtrlNone) {
        hoverControl_ = kCtrlNone;
    }
}

void MusicWidget::OnClick(POINT clientPt) {
    const int hit = HitTestControl(clientPt);
    switch (hit) {
    case kCtrlPlayPause:
        if (mediaMonitor_) mediaMonitor_->TogglePlayPause();
        break;
    case kCtrlPrev:
        if (mediaMonitor_) mediaMonitor_->PreviousTrack();
        break;
    case kCtrlNext:
        if (mediaMonitor_) mediaMonitor_->NextTrack();
        break;
    case kCtrlSeek:
        if (mediaMonitor_) {
            const MusicLayout l = ComputeLayout(
                D2D1::RectF(0.0f, 0.0f, static_cast<float>(width()), static_cast<float>(height())),
                PlayerLayoutStyle(config_),
                config_.gridCols,
                config_.gridRows
            );
            const float w = l.progressTrack.right - l.progressTrack.left;
            if (w > 1.0f) {
                const double frac = std::clamp(static_cast<double>(clientPt.x - l.progressTrack.left) / static_cast<double>(w), 0.0, 1.0);
                mediaMonitor_->SeekToFraction(frac);
            }
        }
        break;
    case kCtrlSpotify:
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd(),L"open",L"spotify:",nullptr,nullptr,SW_SHOWNORMAL))<=32)
            ShellExecuteW(hwnd(),L"open",L"https://open.spotify.com/",nullptr,nullptr,SW_SHOWNORMAL);
        break;
    case kCtrlOutput:
        ::ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case kCtrlRepeat:
        repeatOn_ = !repeatOn_;
        Render();
        break;
    case kCtrlLike:
        liked_ = !liked_;
        Render();
        break;
    default:
        break;
    }
}

void MusicWidget::OnTimer(UINT_PTR timerId) {
    if (timerId == kMusicTimerId) {
        animPhase_ += 0.55f;
        Render();
    }
}

void MusicWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (!menu) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar en gestor de widgets...");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU styleMenu = ::CreatePopupMenu();
    ::AppendMenuW(styleMenu, MF_STRING | (config_.musicStyle == MusicStyle::ClassicDark ? MF_CHECKED : 0), kCmdStyleClassic, L"Clásico oscuro");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.musicStyle == MusicStyle::SplitLight ? MF_CHECKED : 0), kCmdStyleSplitLight, L"Split claro");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.musicStyle == MusicStyle::PanoramicDark ? MF_CHECKED : 0), kCmdStylePanoramic, L"Panorámico");
    ::AppendMenuW(styleMenu, MF_STRING | (config_.musicStyle == MusicStyle::Solid ? MF_CHECKED : 0), kCmdStyleSolid, L"Color de portada");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu), L"Estilo de reproductor");

    ::AppendMenuW(menu, MF_STRING | (config_.showBorder ? MF_CHECKED : 0), kCmdToggleBorder, L"Mostrar borde");
    if (config_.musicStyle != MusicStyle::Solid)
        ::AppendMenuW(menu, MF_STRING | (config_.blurArtBackground ? MF_CHECKED : 0), kCmdToggleBlur, L"Fondo difuminado (portada)");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdPlayPause, L"Reproducir / Pausar");
    ::AppendMenuW(menu, MF_STRING, kCmdPrev, L"Anterior");
    ::AppendMenuW(menu, MF_STRING, kCmdNext, L"Siguiente");
    ::AppendMenuW(menu, MF_STRING, kCmdOpenSound, L"Abrir salida de audio...");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU posMenu = ::CreatePopupMenu();
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapTopRight, L"Superior derecha");
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapTopLeft, L"Superior izquierda");
    ::AppendMenuW(posMenu, MF_STRING, kCmdSnapBottomRight, L"Inferior derecha");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(posMenu), L"Ajustar posición");

    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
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
    case kCmdStyleClassic:
        config_.musicStyle = MusicStyle::ClassicDark; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleSplitLight:
        config_.musicStyle = MusicStyle::SplitLight; Render(); NotifyConfigChanged();
        break;
    case kCmdStylePanoramic:
        config_.musicStyle = MusicStyle::PanoramicDark; Render(); NotifyConfigChanged();
        break;
    case kCmdStyleSolid:
        config_.musicStyle = MusicStyle::Solid; Render(); NotifyConfigChanged();
        break;
    case kCmdToggleBorder:
        config_.showBorder = !config_.showBorder;
        Render();
        NotifyConfigChanged();
        break;
    case kCmdToggleBlur:
        config_.blurArtBackground = !config_.blurArtBackground; Render(); NotifyConfigChanged();
        break;
    case kCmdPlayPause:
        if (mediaMonitor_) mediaMonitor_->TogglePlayPause();
        break;
    case kCmdPrev:
        if (mediaMonitor_) mediaMonitor_->PreviousTrack();
        break;
    case kCmdNext:
        if (mediaMonitor_) mediaMonitor_->NextTrack();
        break;
    case kCmdOpenSound:
        ::ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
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
