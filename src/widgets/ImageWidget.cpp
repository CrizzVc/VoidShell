#include "widgets/ImageWidget.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace voidshell {

namespace {

enum ImageMenuCmd : UINT {
    kCmdEditInManager = 1,
    kCmdPickImage = 2,
    kCmdClearImage = 3,
    kCmdFitCover = 10,
    kCmdFitContain = 11,
    kCmdFitStretch = 12,
    kCmdSizeBase = 20, // 20 + (cols - 2) * 3 + (rows - 2), 9 columnas x 3 filas
    kCmdSizeLast = kCmdSizeBase + (kImageMaxCols - kImageMinCells + 1) * (kImageMaxCells - kImageMinCells + 1),
    kCmdForceResolve = 60,
    kCmdSnapTopRight = 70,
    kCmdSnapTopLeft = 71,
    kCmdSnapBottomRight = 72,
    kCmdRemoveWidget = 80,
    kCmdExit = 90
};

Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeFormat(
    IDWriteFactory* dwrite,
    float size,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign
) {
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
    if (dwrite == nullptr) {
        return fmt;
    }
    if (SUCCEEDED(dwrite->CreateTextFormat(
            L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size, L"", fmt.GetAddressOf()))) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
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
    if (rt && fmt && brush && !text.empty()) {
        rt->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush);
    }
}

void DrawPicturePlaceholder(
    ID2D1RenderTarget* rt,
    ID2D1Factory* factory,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& card,
    const std::wstring& message,
    const std::wstring& subMessage,
    ID2D1Brush* stroke,
    ID2D1Brush* textMain,
    ID2D1Brush* textSub
) {
    const float cw = card.right - card.left;
    const float ch = card.bottom - card.top;
    const float minDim = std::min(cw, ch);
    const float frameW = std::clamp(minDim * 0.36f, 28.0f, 62.0f);
    const float frameH = frameW * 0.78f;
    const D2D1_POINT_2F center = D2D1::Point2F(
        (card.left + card.right) * 0.5f,
        (card.top + card.bottom) * 0.5f - std::clamp(ch * 0.08f, 10.0f, 24.0f)
    );
    const D2D1_RECT_F frame = D2D1::RectF(
        center.x - frameW * 0.5f, center.y - frameH * 0.5f,
        center.x + frameW * 0.5f, center.y + frameH * 0.5f
    );
    const float strokeW = std::clamp(minDim * 0.014f, 1.2f, 2.2f);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(frame, strokeW * 2.0f, strokeW * 2.0f), stroke, strokeW);

    // Small sun + two mountain ridges inside the frame.
    const float sunR = frameW * 0.085f;
    rt->FillEllipse(
        D2D1::Ellipse(
            D2D1::Point2F(frame.left + frameW * 0.28f, frame.top + frameH * 0.28f),
            sunR, sunR
        ),
        stroke
    );
    if (factory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(factory->CreatePathGeometry(path.GetAddressOf())) &&
            SUCCEEDED(path->Open(sink.GetAddressOf()))) {
            const D2D1_POINT_2F p0 = D2D1::Point2F(frame.left + frameW * 0.10f, frame.bottom - frameH * 0.14f);
            const D2D1_POINT_2F p1 = D2D1::Point2F(frame.left + frameW * 0.42f, frame.top + frameH * 0.44f);
            const D2D1_POINT_2F p2 = D2D1::Point2F(frame.left + frameW * 0.64f, frame.bottom - frameH * 0.14f);
            const D2D1_POINT_2F p3 = D2D1::Point2F(frame.left + frameW * 0.55f, frame.top + frameH * 0.62f);
            const D2D1_POINT_2F p4 = D2D1::Point2F(frame.left + frameW * 0.90f, frame.bottom - frameH * 0.14f);
            sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(p1);
            sink->AddLine(p2);
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(p3, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(p4);
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            if (SUCCEEDED(sink->Close())) {
                rt->DrawGeometry(path.Get(), stroke, strokeW);
            }
        }
    }

    const float mainSize = std::clamp(minDim * 0.075f, 9.0f, 15.0f);
    const float subSize = std::clamp(minDim * 0.058f, 8.0f, 12.0f);
    auto mainFmt = MakeFormat(dwriteFactory, mainSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    auto subFmt = MakeFormat(dwriteFactory, subSize, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    const float textTop = frame.bottom + std::clamp(ch * 0.045f, 6.0f, 14.0f);
    DrawTextBox(rt, message, mainFmt.Get(), D2D1::RectF(card.left + 8.0f, textTop, card.right - 8.0f, textTop + mainSize * 1.6f), textMain);
    DrawTextBox(rt, subMessage, subFmt.Get(), D2D1::RectF(card.left + 8.0f, textTop + mainSize * 1.4f, card.right - 8.0f, textTop + mainSize * 1.4f + subSize * 1.6f), textSub);
}

} // namespace

std::uint64_t ImageWidget::GetFileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (path.empty() || !::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return 0;
    }
    const std::uint64_t writeTime =
        (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
        static_cast<std::uint64_t>(data.ftLastWriteTime.dwLowDateTime);
    const std::uint64_t size =
        (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
        static_cast<std::uint64_t>(data.nFileSizeLow);
    return writeTime ^ (size * 0x9E3779B97F4A7C15ULL);
}

ImageWidget::ImageWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config)
    : LayeredWidget(d2dFactory, dwriteFactory), config_(std::move(config)) {
    SetCustomMessageHandler([this](HWND /*hwnd*/, UINT msg, WPARAM wParam, LPARAM /*lParam*/, LRESULT& result) {
        if (msg != WM_DROPFILES) {
            return false;
        }
        const HDROP drop = reinterpret_cast<HDROP>(wParam);
        const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        if (count > 0) {
            std::wstring buf(4096, L'\0');
            const UINT len = ::DragQueryFileW(drop, 0, buf.data(), static_cast<UINT>(buf.size()));
            buf.resize(std::min<std::size_t>(len, buf.size()));
            ::DragFinish(drop);
            if (!buf.empty()) {
                config_.imagePath = std::move(buf);
                cachedPath_.clear();
                cachedStamp_ = 0;
                Render();
                NotifyConfigChanged();
            }
        } else {
            ::DragFinish(drop);
        }
        result = 0;
        return true;
    });
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> ImageWidget::LoadBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path) {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> result;
    if (rt == nullptr || path.empty()) {
        return result;
    }

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.GetAddressOf())))) {
        return result;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(
            path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
        return result;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) {
        return result;
    }

    UINT srcW = 0;
    UINT srcH = 0;
    if (FAILED(frame->GetSize(&srcW, &srcH)) || srcW == 0 || srcH == 0) {
        return result;
    }

    constexpr UINT kMaxDim = 2048;
    UINT dstW = srcW;
    UINT dstH = srcH;
    if (srcW > kMaxDim || srcH > kMaxDim) {
        const double scale = static_cast<double>(kMaxDim) / static_cast<double>(std::max(srcW, srcH));
        dstW = std::max<UINT>(1, static_cast<UINT>(srcW * scale));
        dstH = std::max<UINT>(1, static_cast<UINT>(srcH * scale));
    }

    Microsoft::WRL::ComPtr<IWICBitmapSource> source = frame;
    if (dstW != srcW || dstH != srcH) {
        Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), dstW, dstH, WICBitmapInterpolationModeFant))) {
            source = scaler;
        } else {
            dstW = srcW;
            dstH = srcH;
        }
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(
            source.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return result;
    }

    const UINT stride = dstW * 4;
    const std::size_t totalBytes = static_cast<std::size_t>(stride) * dstH;
    if (totalBytes == 0 || totalBytes > 64ULL * 1024ULL * 1024ULL) {
        return result;
    }

    std::vector<std::uint8_t> bgra(totalBytes);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(bgra.size()), bgra.data()))) {
        return result;
    }

    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );
    rt->CreateBitmap(
        D2D1::SizeU(dstW, dstH),
        bgra.data(),
        stride,
        props,
        result.ReleaseAndGetAddressOf()
    );
    return result;
}

bool ImageWidget::PickImagePath(HWND owner, std::wstring& outPath) {
    std::wstring file(2048, L'\0');
    std::wstring initialDir;
    if (!outPath.empty()) {
        const std::size_t slash = outPath.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            initialDir = outPath.substr(0, slash);
        }
    }

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter =
        L"Imágenes (*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.tif;*.tiff;*.ico)\0"
        L"*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.tif;*.tiff;*.ico\0"
        L"Todos los archivos (*.*)\0*.*\0";
    ofn.lpstrFile = file.data();
    ofn.nMaxFile = static_cast<DWORD>(file.size());
    ofn.lpstrInitialDir = initialDir.empty() ? nullptr : initialDir.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;

    if (!::GetOpenFileNameW(&ofn)) {
        return false;
    }
    outPath.assign(file.c_str());
    return !outPath.empty();
}

std::wstring ImageWidget::FileNameFromPath(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? path : path.substr(slash + 1);
}

void ImageWidget::DrawImageCard(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    ID2D1Bitmap* bitmap,
    bool hovered,
    bool dragging,
    bool autoArrangeWarning
) {
    if (rt == nullptr || dwriteFactory == nullptr) {
        return;
    }

    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    if (w <= 8.0f || h <= 8.0f) {
        return;
    }

    const float minDim = std::min(w, h);
    const float pad = std::clamp(minDim * 0.035f, 3.0f, 8.0f);
    const float radius = std::clamp(minDim * 0.09f, 8.0f, 20.0f);
    const D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
        D2D1::RectF(bounds.left + pad, bounds.top + pad, bounds.right - pad, bounds.bottom - pad),
        radius, radius
    );
    const float cw = card.rect.right - card.rect.left;
    const float ch = card.rect.bottom - card.rect.top;
    if (cw <= 4.0f || ch <= 4.0f) {
        return;
    }

    float alpha = std::clamp(config.opacity, 0.25f, 0.96f);
    if (dragging) {
        alpha = std::min(0.96f, alpha + 0.10f);
    } else if (hovered) {
        alpha = std::min(0.96f, alpha + 0.06f);
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, borderBrush, secondaryBrush, textMain, warnBrush;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.055f, 0.070f, 0.100f, alpha), bgBrush.GetAddressOf());
    rt->CreateSolidColorBrush(
        dragging ? D2D1::ColorF(0.92f, 0.94f, 0.97f, 0.78f)
                 : (hovered ? D2D1::ColorF(0.92f, 0.94f, 0.97f, 0.48f)
                            : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f)),
        borderBrush.GetAddressOf()
    );
    rt->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.80f, 0.88f, 0.58f), secondaryBrush.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.94f, 0.97f, 0.92f), textMain.GetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.94f), warnBrush.GetAddressOf());

    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (config.showBackground) {
        rt->FillRoundedRectangle(card, bgBrush.Get());
    }

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    rt->GetFactory(factory.GetAddressOf());

    bool clipped = false;
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    Microsoft::WRL::ComPtr<ID2D1Layer> layer;
    if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(card, clipGeom.GetAddressOf())) &&
        SUCCEEDED(rt->CreateLayer(layer.GetAddressOf()))) {
        rt->PushLayer(D2D1::LayerParameters(card.rect, clipGeom.Get()), layer.Get());
        clipped = true;
    }

    if (bitmap != nullptr) {
        const D2D1_SIZE_F bmpSize = bitmap->GetSize();
        if (bmpSize.width > 0.0f && bmpSize.height > 0.0f) {
            D2D1_RECT_F src{ 0.0f, 0.0f, bmpSize.width, bmpSize.height };
            D2D1_RECT_F dest = card.rect;

            const float bmpAspect = bmpSize.width / bmpSize.height;
            const float destAspect = cw / ch;

            if (config.imageFit == ImageFit::Stretch) {
                // dest = card.rect, src = full image
            } else if (config.imageFit == ImageFit::Contain) {
                if (bmpAspect > destAspect) {
                    const float dh = cw / bmpAspect;
                    const float dy = (ch - dh) * 0.5f;
                    dest = D2D1::RectF(card.rect.left, card.rect.top + dy, card.rect.right, card.rect.top + dy + dh);
                } else {
                    const float dw = ch * bmpAspect;
                    const float dx = (cw - dw) * 0.5f;
                    dest = D2D1::RectF(card.rect.left + dx, card.rect.top, card.rect.left + dx + dw, card.rect.bottom);
                }
            } else { // Cover
                if (bmpAspect > destAspect) {
                    const float cropW = bmpSize.height * destAspect;
                    src.left = (bmpSize.width - cropW) * 0.5f;
                    src.right = src.left + cropW;
                } else if (bmpAspect < destAspect) {
                    const float cropH = bmpSize.width / destAspect;
                    src.top = (bmpSize.height - cropH) * 0.5f;
                    src.bottom = src.top + cropH;
                }
            }

            rt->DrawBitmap(
                bitmap, dest, alpha,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src
            );
        }
    } else {
        const bool missing = !config.imagePath.empty();
        DrawPicturePlaceholder(
            rt, factory.Get(), dwriteFactory, card.rect,
            missing ? L"Imagen no disponible" : L"Sin imagen",
            missing ? FileNameFromPath(config.imagePath) : L"Clic o arrastra una imagen",
            secondaryBrush.Get(), textMain.Get(), secondaryBrush.Get()
        );
    }

    if (clipped) {
        rt->PopLayer();
    }

    if (config.showBorder) {
        rt->DrawRoundedRectangle(card, borderBrush.Get(), dragging ? 1.8f : (hovered ? 1.4f : 1.0f));
    }
    if (autoArrangeWarning) {
        rt->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(card.rect.right - pad * 1.8f, card.rect.bottom - pad * 1.8f), 3.5f, 3.5f),
            warnBrush.Get()
        );
    }
}

void ImageWidget::OnWindowCreated() {
    ::DragAcceptFiles(hwnd(), TRUE);
}

void ImageWidget::OnDeviceResourcesDiscarded() {
    bitmap_.Reset();
    cachedPath_.clear();
    cachedStamp_ = 0;
}

void ImageWidget::SyncBitmap(ID2D1RenderTarget* rt) {
    if (config_.imagePath.empty()) {
        bitmap_.Reset();
        cachedPath_.clear();
        cachedStamp_ = 0;
        return;
    }
    const std::uint64_t stamp = GetFileStamp(config_.imagePath);
    if (cachedPath_ == config_.imagePath && cachedStamp_ == stamp) {
        return;
    }
    cachedPath_ = config_.imagePath;
    cachedStamp_ = stamp;
    bitmap_ = LoadBitmapFromFile(rt, config_.imagePath);
}

void ImageWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    SyncBitmap(rt);
    DrawImageCard(
        rt, dwriteFactory(),
        D2D1::RectF(0.0f, 0.0f, width, height),
        config_,
        bitmap_.Get(),
        isHovered(), isDragging(),
        status_.autoArrangeEnabled
    );
}

void ImageWidget::SetConfig(const ClockConfig& next, bool redraw) {
    config_ = next;
    if (redraw) {
        Render();
    }
}

void ImageWidget::SetStatusInfo(ClockStatusInfo info) {
    const bool warnChanged = (status_.autoArrangeEnabled != info.autoArrangeEnabled);
    status_ = std::move(info);
    if (warnChanged) {
        Render();
    }
}

void ImageWidget::NotifyConfigChanged() {
    if (onConfigChanged_) {
        onConfigChanged_(config_);
    }
}

void ImageWidget::OnClick(POINT /*clientPt*/) {
    std::wstring path = config_.imagePath;
    if (PickImagePath(hwnd(), path)) {
        config_.imagePath = std::move(path);
        cachedPath_.clear();
        cachedStamp_ = 0;
        Render();
        NotifyConfigChanged();
    }
}

void ImageWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar en gestor de widgets...");
    ::AppendMenuW(menu, MF_STRING, kCmdPickImage, L"Elegir imagen...");
    ::AppendMenuW(menu, MF_STRING | (config_.imagePath.empty() ? MF_GRAYED : 0), kCmdClearImage, L"Quitar imagen");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU fitMenu = ::CreatePopupMenu();
    ::AppendMenuW(fitMenu, MF_STRING | (config_.imageFit == ImageFit::Cover ? MF_CHECKED : 0), kCmdFitCover, L"Cubrir");
    ::AppendMenuW(fitMenu, MF_STRING | (config_.imageFit == ImageFit::Contain ? MF_CHECKED : 0), kCmdFitContain, L"Contener");
    ::AppendMenuW(fitMenu, MF_STRING | (config_.imageFit == ImageFit::Stretch ? MF_CHECKED : 0), kCmdFitStretch, L"Estirar");
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fitMenu), L"Ajuste de imagen");

    HMENU sizeMenu = ::CreatePopupMenu();
    for (int cols = kImageMinCells; cols <= kImageMaxCols; ++cols) {
        for (int rows = kImageMinCells; rows <= kImageMaxCells; ++rows) {
            const UINT cmd = static_cast<UINT>(kCmdSizeBase + (cols - kImageMinCells) * 3 + (rows - kImageMinCells));
            wchar_t label[32]{};
            std::swprintf(label, 32, L"%d×%d casillas", cols, rows);
            ::AppendMenuW(sizeMenu, MF_STRING | (config_.gridCols == cols && config_.gridRows == rows ? MF_CHECKED : 0), cmd, label);
        }
    }
    ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizeMenu), L"Tamaño (2×2 a 10×4)");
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
        infoLine, sizeof(infoLine) / sizeof(wchar_t),
        L"Celda: %dx%d px  |  Pos: (%d,%d)  |  %dx%d",
        status_.cellWidth, status_.cellHeight,
        status_.gridCol, status_.gridRow,
        config_.gridCols, config_.gridRows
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
        screenPt.x, screenPt.y,
        0, hwnd(), nullptr
    );
    ::PostMessageW(hwnd(), WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    switch (cmd) {
    case kCmdEditInManager:
        if (onEdit_) onEdit_();
        break;
    case kCmdPickImage: {
        std::wstring path = config_.imagePath;
        if (PickImagePath(hwnd(), path)) {
            config_.imagePath = std::move(path);
            cachedPath_.clear();
            cachedStamp_ = 0;
            Render();
            NotifyConfigChanged();
        }
        break;
    }
    case kCmdClearImage:
        config_.imagePath.clear();
        cachedPath_.clear();
        cachedStamp_ = 0;
        Render();
        NotifyConfigChanged();
        break;
    case kCmdFitCover:
    case kCmdFitContain:
    case kCmdFitStretch:
        config_.imageFit = static_cast<ImageFit>(cmd - kCmdFitCover);
        Render();
        NotifyConfigChanged();
        break;
    default:
        if (cmd >= kCmdSizeBase && cmd < kCmdSizeLast) {
            const int offset = static_cast<int>(cmd - kCmdSizeBase);
            config_.gridCols = kImageMinCells + offset / 3;
            config_.gridRows = kImageMinCells + offset % 3;
            if (onSizeChanged_) {
                onSizeChanged_(config_);
            }
        } else {
            switch (cmd) {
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
        break;
    }
}

} // namespace voidshell
