#include "widgets/ImageWidget.hpp"

#include <windows.h>
#include <shellapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cwchar>
#include <utility>

namespace voidshell {

namespace {

enum ImageMenuCmd : UINT {
    kCmdEditInManager = 1,
    kCmdForceResolve = 20,
    kCmdSnapTopRight = 30,
    kCmdSnapTopLeft = 31,
    kCmdSnapBottomRight = 32,
    kCmdRemoveWidget = 40,
    kCmdExit = 50
};

}

ImageWidget::ImageWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config)
    : LayeredWidget(d2dFactory, dwriteFactory), config_(std::move(config)) {}

void ImageWidget::SetConfig(const ClockConfig& next, bool redraw) {
    const bool pathChanged = (next.imagePath != config_.imagePath);
    config_ = next;
    if (pathChanged) {
        bitmap_.Reset();
        cachedPath_.clear();
    }
    if (redraw) {
        Render();
    }
}

void ImageWidget::SetStatusInfo(ClockStatusInfo info) {
    status_ = std::move(info);
    Render();
}

void ImageWidget::OnDeviceResourcesDiscarded() {
    bitmap_.Reset();
    cachedPath_.clear();
}

void ImageWidget::LoadImage(ID2D1RenderTarget* rt) {
    if (!rt || config_.imagePath.empty() || cachedPath_ == config_.imagePath) {
        return;
    }

    cachedPath_ = config_.imagePath;
    bitmap_.Reset();

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.GetAddressOf())))) {
        return;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(
            config_.imagePath.c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnLoad,
            decoder.GetAddressOf()))) {
        return;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) {
        return;
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf()))) {
        return;
    }
    if (FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return;
    }

    rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, bitmap_.GetAddressOf());
}

void ImageWidget::DrawImageCard(
    ID2D1RenderTarget* rt,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    ID2D1Bitmap* bitmap,
    bool hovered,
    bool dragging
) {
    if (!rt) {
        return;
    }

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.GetAddressOf());
    const float radius = std::clamp(std::min(bounds.right - bounds.left, bounds.bottom - bounds.top) * 0.045f, 8.0f, 18.0f);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(bounds, radius, radius);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fallback, border;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.10f, 0.14f, config.opacity), fallback.GetAddressOf());
    rt->CreateSolidColorBrush(
        dragging ? ClockWidget::RgbToColorF(config.accentRgb, 0.90f)
                 : D2D1::ColorF(1.0f, 1.0f, 1.0f, hovered ? 0.34f : 0.16f),
        border.GetAddressOf()
    );

    rt->FillRoundedRectangle(rr, fallback.Get());

    if (bitmap) {
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clip;
        Microsoft::WRL::ComPtr<ID2D1Layer> layer;
        if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(rr, clip.GetAddressOf())) &&
            SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
            rt->PushLayer(D2D1::LayerParameters(bounds, clip.Get()), layer.Get());
        }

        const D2D1_SIZE_F source = bitmap->GetSize();
        const float bw = bounds.right - bounds.left;
        const float bh = bounds.bottom - bounds.top;
        const float scale = std::max(bw / source.width, bh / source.height);
        const float dw = source.width * scale;
        const float dh = source.height * scale;
        const D2D1_RECT_F dest = D2D1::RectF(
            bounds.left + (bw - dw) * 0.5f,
            bounds.top + (bh - dh) * 0.5f,
            bounds.left + (bw - dw) * 0.5f + dw,
            bounds.top + (bh - dh) * 0.5f + dh
        );
        rt->DrawBitmap(bitmap, dest, std::clamp(config.opacity, 0.25f, 1.0f), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

        if (layer) {
            rt->PopLayer();
        }
    }

    rt->DrawRoundedRectangle(rr, border.Get(), dragging ? 2.0f : 1.0f);
}

void ImageWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    LoadImage(rt);
    DrawImageCard(rt, D2D1::RectF(0.0f, 0.0f, width, height), config_, bitmap_.Get(), isHovered(), isDragging());
}

void ImageWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (!menu) return;
    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar en el gestor");
    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopRight, L"Ajustar arriba a la derecha");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopLeft, L"Ajustar arriba a la izquierda");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapBottomRight, L"Ajustar abajo a la derecha");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdRemoveWidget, L"Eliminar widget");
    ::AppendMenuW(menu, MF_STRING, kCmdExit, L"Salir");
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
    ::DestroyMenu(menu);

    switch (cmd) {
    case kCmdEditInManager:
        if (onEdit_) onEdit_();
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
    }
}

} // namespace voidshell
