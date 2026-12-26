#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>

namespace voidshell {

class LayeredWidget {
public:
    using MoveCallback = std::function<void(POINT newTopLeftInParent, bool finishedDrag)>;
    using MessageHandler = std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)>;

    LayeredWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory);
    virtual ~LayeredWidget();

    LayeredWidget(const LayeredWidget&) = delete;
    LayeredWidget& operator=(const LayeredWidget&) = delete;

    bool Create(HINSTANCE hInstance, const wchar_t* className, const wchar_t* title, int width, int height);
    void Destroy() noexcept;

    void SetBounds(int x, int y, int width, int height);
    void Render();
    void ShowInactive() const noexcept;

    void SetMoveCallback(MoveCallback cb) { onMove_ = std::move(cb); }
    void SetCustomMessageHandler(MessageHandler handler) { customMessageHandler_ = std::move(handler); }

    HWND hwnd() const noexcept { return hwnd_; }
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    POINT position() const noexcept { return position_; }
    bool isHovered() const noexcept { return hovered_; }
    bool isDragging() const noexcept { return dragging_; }

protected:
    virtual void OnWindowCreated() {}
    virtual void OnRender(ID2D1DCRenderTarget* rt, float width, float height) = 0;
    virtual void OnDeviceResourcesCreated(ID2D1DCRenderTarget* /*rt*/) {}
    virtual void OnDeviceResourcesDiscarded() {}
    virtual void OnClick(POINT /*clientPt*/) {}
    virtual void OnPointerMove(POINT /*clientPt*/) {}
    virtual void OnContextMenu(POINT /*screenPt*/) {}
    virtual void OnTimer(UINT_PTR /*timerId*/) {}
    virtual void OnHoverChanged(bool /*hovered*/) {}

    ID2D1Factory* d2dFactory() const noexcept { return d2dFactory_; }
    IDWriteFactory* dwriteFactory() const noexcept { return dwriteFactory_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureSurface(int width, int height);
    void ReleaseSurface() noexcept;
    bool EnsureRenderTarget();
    void ReleaseRenderTarget() noexcept;

    ID2D1Factory* d2dFactory_ = nullptr;
    IDWriteFactory* dwriteFactory_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> renderTarget_;

    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dibBitmap_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;

    POINT position_{};
    int width_ = 0;
    int height_ = 0;

    bool hovered_ = false;
    bool trackingMouseLeave_ = false;
    bool potentialDrag_ = false;
    bool dragging_ = false;
    POINT dragStartCursor_{};
    POINT dragStartPos_{};

    MoveCallback onMove_;
    MessageHandler customMessageHandler_;
};

} // namespace voidshell
