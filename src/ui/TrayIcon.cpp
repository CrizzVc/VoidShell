#include "ui/TrayIcon.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace voidshell {

TrayIcon::~TrayIcon() {
    Destroy();
}

HICON TrayIcon::CreateVoidShellIcon() noexcept {
    constexpr int kSize = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDC = ::GetDC(nullptr);
    HBITMAP colorBmp = ::CreateDIBSection(screenDC, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ::ReleaseDC(nullptr, screenDC);
    if (colorBmp == nullptr || bits == nullptr) {
        return nullptr;
    }

    auto* pixels = static_cast<std::uint32_t*>(bits);
    auto pack = [](int a, int r, int g, int b) -> std::uint32_t {
        return (static_cast<std::uint32_t>(std::clamp(a, 0, 255)) << 24) |
               (static_cast<std::uint32_t>(std::clamp(r, 0, 255)) << 16) |
               (static_cast<std::uint32_t>(std::clamp(g, 0, 255)) << 8) |
               static_cast<std::uint32_t>(std::clamp(b, 0, 255));
    };

    // Draw a crisp rounded dark tile with a glowing blue 2x2 widget grid glyph.
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float fx = static_cast<float>(x) + 0.5f;
            const float fy = static_cast<float>(y) + 0.5f;

            // Signed distance to rounded box [2..30] with radius 8
            const float qx = std::fabs(fx - 16.0f) - 6.0f;
            const float qy = std::fabs(fy - 16.0f) - 6.0f;
            const float dx = std::max(qx, 0.0f);
            const float dy = std::max(qy, 0.0f);
            const float sdf = std::sqrt(dx * dx + dy * dy) + std::min(std::max(qx, qy), 0.0f) - 8.0f;

            if (sdf > 0.8f) {
                pixels[y * kSize + x] = 0;
                continue;
            }

            const float alpha = std::clamp(0.8f - sdf, 0.0f, 1.0f);
            int r = 18;
            int g = 24;
            int b = 38;

            // Subtle blue border ring
            if (sdf > -1.6f) {
                r = 96;
                g = 165;
                b = 250;
            }

            // 2x2 rounded cells inside icon
            auto inCell = [&](int cx0, int cy0, int cx1, int cy1) {
                return x >= cx0 && x <= cx1 && y >= cy0 && y <= cy1;
            };
            if (inCell(8, 8, 14, 14)) {
                r = 96; g = 165; b = 250;
            } else if (inCell(17, 8, 23, 14) || inCell(8, 17, 14, 23)) {
                r = 226; g = 232; b = 240;
            } else if (inCell(17, 17, 23, 23)) {
                r = 56; g = 189; b = 248;
            }

            pixels[y * kSize + x] = pack(static_cast<int>(alpha * 255.0f), r, g, b);
        }
    }

    HBITMAP maskBmp = ::CreateBitmap(kSize, kSize, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colorBmp;
    ii.hbmMask = maskBmp;
    HICON icon = ::CreateIconIndirect(&ii);

    ::DeleteObject(colorBmp);
    if (maskBmp != nullptr) {
        ::DeleteObject(maskBmp);
    }
    return icon;
}

bool TrayIcon::Create(HWND ownerHwnd, UINT callbackMessage, const wchar_t* tooltip) {
    Destroy();

    if (ownerHwnd == nullptr) {
        return false;
    }

    icon_ = CreateVoidShellIcon();

    nid_ = {};
    nid_.cbSize = sizeof(NOTIFYICONDATAW);
    nid_.hWnd = ownerHwnd;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = callbackMessage;
    nid_.hIcon = icon_ != nullptr ? icon_ : ::LoadIconW(nullptr, IDI_APPLICATION);
    if (tooltip != nullptr) {
        ::lstrcpynW(nid_.szTip, tooltip, static_cast<int>(sizeof(nid_.szTip) / sizeof(wchar_t)));
    }

    added_ = ::Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    return added_;
}

void TrayIcon::Restore() {
    if (nid_.hWnd == nullptr) {
        return;
    }
    added_ = ::Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
}

void TrayIcon::UpdateTooltip(const wchar_t* tooltip) {
    if (!added_ || tooltip == nullptr) {
        return;
    }
    ::lstrcpynW(nid_.szTip, tooltip, static_cast<int>(sizeof(nid_.szTip) / sizeof(wchar_t)));
    nid_.uFlags = NIF_TIP;
    ::Shell_NotifyIconW(NIM_MODIFY, &nid_);
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

void TrayIcon::Destroy() noexcept {
    if (added_) {
        ::Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    if (icon_ != nullptr) {
        ::DestroyIcon(icon_);
        icon_ = nullptr;
    }
    nid_ = {};
}

} // namespace voidshell
