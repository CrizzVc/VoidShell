#include "ui/LayeredWidget.hpp"

#include <windowsx.h>
#include <algorithm>
#include <cstdlib>

namespace voidshell {

LayeredWidget::LayeredWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory)
    : d2dFactory_(d2dFactory), dwriteFactory_(dwriteFactory) {}

LayeredWidget::~LayeredWidget() {
    Destroy();
}

bool LayeredWidget::Create(HINSTANCE hInstance, const wchar_t* className, const wchar_t* title, int width, int height) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &LayeredWidget::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = className;

    if (!::RegisterClassExW(&wc)) {
        if (::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    width_ = std::max(1, width);
    height_ = std::max(1, height);

    // WS_POPUP: borderless widget window
    // WS_EX_LAYERED: per-pixel alpha via UpdateLayeredWindow
    // WS_EX_TOOLWINDOW: excluded from Taskbar and Alt+Tab
    // WS_EX_NOACTIVATE: never steals focus from active applications
    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        className,
        title,
        WS_POPUP,
        0, 0,
        width_, height_,
        nullptr,
        nullptr,
        hInstance,
        this
    );

    if (hwnd_ == nullptr) {
        return false;
    }

    if (!EnsureSurface(width_, height_) || !EnsureRenderTarget()) {
        Destroy();
        return false;
    }

    OnWindowCreated();
    return true;
}

void LayeredWidget::Destroy() noexcept {
    ReleaseRenderTarget();
    ReleaseSurface();

    if (hwnd_ != nullptr) {
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void LayeredWidget::SetBounds(int x, int y, int width, int height) {
    const int nextW = std::max(1, width);
    const int nextH = std::max(1, height);
    const bool sizeChanged = (nextW != width_ || nextH != height_);

    position_ = { x, y };
    width_ = nextW;
    height_ = nextH;

    if (sizeChanged) {
        EnsureSurface(width_, height_);
    }

    if (hwnd_ != nullptr) {
        ::SetWindowPos(
            hwnd_,
            HWND_TOP,
            position_.x,
            position_.y,
            width_,
            height_,
            SWP_NOACTIVATE
        );
    }
}

void LayeredWidget::ShowInactive() const noexcept {
    if (hwnd_ != nullptr) {
        ::ShowWindow(hwnd_, SW_SHOWNA);
    }
}

bool LayeredWidget::EnsureSurface(int width, int height) {
    ReleaseSurface();

    HDC screenDC = ::GetDC(nullptr);
    if (screenDC == nullptr) {
        return false;
    }

    memDC_ = ::CreateCompatibleDC(screenDC);
    if (memDC_ == nullptr) {
        ::ReleaseDC(nullptr, screenDC);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down DIB for Direct2D
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    dibBitmap_ = ::CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ::ReleaseDC(nullptr, screenDC);

    if (dibBitmap_ == nullptr) {
        ReleaseSurface();
        return false;
    }

    oldBitmap_ = ::SelectObject(memDC_, dibBitmap_);
    return true;
}

void LayeredWidget::ReleaseSurface() noexcept {
    if (memDC_ != nullptr && oldBitmap_ != nullptr) {
        ::SelectObject(memDC_, oldBitmap_);
        oldBitmap_ = nullptr;
    }
    if (dibBitmap_ != nullptr) {
        ::DeleteObject(dibBitmap_);
        dibBitmap_ = nullptr;
    }
    if (memDC_ != nullptr) {
        ::DeleteDC(memDC_);
        memDC_ = nullptr;
    }
}

bool LayeredWidget::EnsureRenderTarget() {
    if (renderTarget_) {
        return true;
    }
    if (d2dFactory_ == nullptr) {
        return false;
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );

    const HRESULT hr = d2dFactory_->CreateDCRenderTarget(&props, renderTarget_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return false;
    }

    OnDeviceResourcesCreated(renderTarget_.Get());
    return true;
}

void LayeredWidget::ReleaseRenderTarget() noexcept {
    if (renderTarget_) {
        OnDeviceResourcesDiscarded();
        renderTarget_.Reset();
    }
}

void LayeredWidget::Render() {
    if (hwnd_ == nullptr || memDC_ == nullptr || width_ <= 0 || height_ <= 0) {
        return;
    }
    if (!EnsureRenderTarget()) {
        return;
    }

    RECT rc{ 0, 0, width_, height_ };
    if (FAILED(renderTarget_->BindDC(memDC_, &rc))) {
        return;
    }

    renderTarget_->BeginDraw();
    renderTarget_->Clear(D2D1::ColorF(0, 0, 0, 0));
    OnRender(renderTarget_.Get(), static_cast<float>(width_), static_cast<float>(height_));
    const HRESULT hr = renderTarget_->EndDraw();

    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseRenderTarget();
        return;
    }

    POINT ptSrc{ 0, 0 };
    SIZE wndSize{ width_, height_ };
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    // Pass pptDst = nullptr so SetWindowPos exclusively owns window position in SHELLDLL_DefView coordinates.
    ::UpdateLayeredWindow(hwnd_, nullptr, nullptr, &wndSize, memDC_, &ptSrc, 0, &blend, ULW_ALPHA);
}

LRESULT CALLBACK LayeredWidget::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LayeredWidget* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<LayeredWidget*>(createStruct->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<LayeredWidget*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self != nullptr) {
        return self->WndProc(msg, wParam, lParam);
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT LayeredWidget::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (customMessageHandler_) {
        LRESULT handledResult = 0;
        if (customMessageHandler_(hwnd_, msg, wParam, lParam, handledResult)) {
            return handledResult;
        }
    }

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_TIMER:
        OnTimer(wParam);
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

        if (!hovered_) {
            hovered_ = true;
            OnHoverChanged(true);
            Render();
        }

        if (potentialDrag_ || dragging_) {
            POINT cursor{};
            ::GetCursorPos(&cursor);
            const int dx = cursor.x - dragStartCursor_.x;
            const int dy = cursor.y - dragStartCursor_.y;

            if (!dragging_ && (std::abs(dx) >= 6 || std::abs(dy) >= 6)) {
                dragging_ = true;
                Render();
            }

            if (dragging_) {
                position_ = { dragStartPos_.x + dx, dragStartPos_.y + dy };
                ::SetWindowPos(hwnd_, HWND_TOP, position_.x, position_.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                if (onMove_) {
                    onMove_(position_, false);
                }
            }
        } else {
            POINT clientPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            OnPointerMove(clientPt);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        trackingMouseLeave_ = false;
        if (hovered_) {
            hovered_ = false;
            OnHoverChanged(false);
            Render();
        }
        return 0;

    case WM_LBUTTONDOWN:
        ::SetCapture(hwnd_);
        potentialDrag_ = true;
        dragging_ = false;
        ::GetCursorPos(&dragStartCursor_);
        dragStartPos_ = position_;
        return 0;

    case WM_LBUTTONUP: {
        const bool wasDragging = dragging_;
        potentialDrag_ = false;
        dragging_ = false;
        if (::GetCapture() == hwnd_) {
            ::ReleaseCapture();
        }

        if (wasDragging) {
            if (onMove_) {
                onMove_(position_, true);
            }
            Render();
        } else {
            POINT clientPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            OnClick(clientPt);
        }
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (potentialDrag_ || dragging_) {
            potentialDrag_ = false;
            dragging_ = false;
            Render();
        }
        return 0;

    case WM_RBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ::ClientToScreen(hwnd_, &pt);
        OnContextMenu(pt);
        return 0;
    }

    case WM_DESTROY:
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace voidshell
