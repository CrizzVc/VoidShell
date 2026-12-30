#include "widgets/AppWidget.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>

#include "widgets/ImageWidget.hpp"

namespace voidshell {

namespace {

enum AppMenuCommand : UINT {
    kCmdEditInManager = 1,
    kCmdPickShortcut = 2,
    kCmdPickIcon = 3,
    kCmdClearIcon = 4,
    kCmdToggleBackground = 5,
    kCmdPickBackgroundColor = 6,
    kCmdToggleIconInset = 7,
    kCmdFitCover = 10,
    kCmdFitContain = 11,
    kCmdFitStretch = 12,
    kCmdForceResolve = 20,
    kCmdSnapTopRight = 30,
    kCmdSnapTopLeft = 31,
    kCmdSnapBottomRight = 32,
    kCmdRemoveWidget = 40,
    kCmdExit = 50
};

class ComApartmentScope {
public:
    ComApartmentScope() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        initialized_ = hr == S_OK || hr == S_FALSE;
        valid_ = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }

    ~ComApartmentScope() {
        if (initialized_) {
            ::CoUninitialize();
        }
    }

    bool valid() const noexcept { return valid_; }

private:
    bool initialized_ = false;
    bool valid_ = false;
};

bool PickFile(HWND owner, const wchar_t* filter, std::wstring& outPath) {
    std::wstring file(4096, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!::GetOpenFileNameW(&dialog)) {
        return false;
    }
    outPath.assign(file.c_str());
    return !outPath.empty();
}

Microsoft::WRL::ComPtr<IWICImagingFactory> CreateWicFactory() {
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    ::CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())
    );
    return factory;
}

} // namespace

AppWidget::AppWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config)
    : LayeredWidget(d2dFactory, dwriteFactory), config_(std::move(config)) {
    SetCustomMessageHandler([this](HWND, UINT msg, WPARAM wParam, LPARAM, LRESULT& result) {
        if (msg != WM_DROPFILES) {
            return false;
        }
        const HDROP drop = reinterpret_cast<HDROP>(wParam);
        const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        if (count > 0) {
            const UINT length = ::DragQueryFileW(drop, 0, nullptr, 0);
            std::wstring path(static_cast<std::size_t>(length) + 1, L'\0');
            ::DragQueryFileW(drop, 0, path.data(), length + 1);
            path.resize(length);
            AcceptShortcut(path);
        }
        ::DragFinish(drop);
        result = 0;
        return true;
    });
}

bool AppWidget::PickShortcutPath(HWND owner, std::wstring& outPath) {
    return PickFile(
        owner,
        L"Accesos directos (*.lnk)\0*.lnk\0Aplicaciones (*.exe)\0*.exe\0Todos los archivos (*.*)\0*.*\0",
        outPath
    );
}

bool AppWidget::PickIconPath(HWND owner, std::wstring& outPath) {
    return PickFile(
        owner,
        L"Imágenes (*.png;*.jpg;*.jpeg)\0*.png;*.jpg;*.jpeg\0Todos los archivos (*.*)\0*.*\0",
        outPath
    );
}

bool AppWidget::PickBackgroundColor(HWND owner, std::uint32_t& rgb) {
    static COLORREF customColors[16]{};
    CHOOSECOLORW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.rgbResult = RGB((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu);
    dialog.lpCustColors = customColors;
    dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!::ChooseColorW(&dialog)) {
        return false;
    }
    rgb = (static_cast<std::uint32_t>(GetRValue(dialog.rgbResult)) << 16)
        | (static_cast<std::uint32_t>(GetGValue(dialog.rgbResult)) << 8)
        | static_cast<std::uint32_t>(GetBValue(dialog.rgbResult));
    return true;
}

bool AppWidget::ResolveShortcut(const std::wstring& path, ClockConfig& config, std::wstring* error) {
    const std::wstring extension = [&]() {
        std::wstring value = std::filesystem::path(path).extension().wstring();
        std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
            return static_cast<wchar_t>(std::towlower(ch));
        });
        return value;
    }();

    if (extension != L".lnk") {
        if (extension != L".exe" || ::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (error) *error = L"Selecciona un acceso directo .lnk o un ejecutable .exe válido.";
            return false;
        }
        config.appTargetPath = path;
        config.appArguments.clear();
        config.appWorkingDirectory = std::filesystem::path(path).parent_path().wstring();
        config.appIconPath = path;
        config.appIconIndex = 0;
        config.name = std::filesystem::path(path).stem().wstring();
        return true;
    }

    const HRESULT initHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool mustUninitialize = initHr == S_OK || initHr == S_FALSE;
    if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) {
        if (error) *error = L"No se pudo iniciar COM para leer el acceso directo.";
        return false;
    }

    bool success = false;
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> persist;
    if (SUCCEEDED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.GetAddressOf()))) &&
        SUCCEEDED(link.As(&persist)) &&
        SUCCEEDED(persist->Load(path.c_str(), STGM_READ))) {
        constexpr int kPathCapacity = 32768;
        wchar_t target[kPathCapacity]{};
        wchar_t arguments[2048]{};
        wchar_t workingDirectory[kPathCapacity]{};
        WIN32_FIND_DATAW findData{};
        if (SUCCEEDED(link->GetPath(target, kPathCapacity, &findData, SLGP_UNCPRIORITY)) && target[0] != L'\0') {
            link->GetArguments(arguments, static_cast<int>(std::size(arguments)));
            link->GetWorkingDirectory(workingDirectory, kPathCapacity);

            wchar_t iconPath[kPathCapacity]{};
            int iconIndex = 0;
            if (FAILED(link->GetIconLocation(iconPath, kPathCapacity, &iconIndex)) || iconPath[0] == L'\0') {
                wcscpy_s(iconPath, target);
                iconIndex = 0;
            }

            config.appTargetPath = target;
            config.appArguments = arguments;
            config.appWorkingDirectory = workingDirectory;
            config.appIconPath = iconPath;
            config.appIconIndex = iconIndex;
            config.name = std::filesystem::path(path).stem().wstring();
            success = true;
        }
    }

    persist.Reset();
    link.Reset();
    if (mustUninitialize) {
        ::CoUninitialize();
    }
    if (!success && error) {
        *error = L"No se pudo leer el destino del acceso directo.";
    }
    return success;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> AppWidget::LoadIconBitmap(ID2D1RenderTarget* rt, const ClockConfig& config) {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    if (!rt) {
        return bitmap;
    }
    ComApartmentScope apartment;
    if (!apartment.valid()) {
        return bitmap;
    }
    if (!config.appIconImagePath.empty()) {
        return ImageWidget::LoadBitmapFromFile(rt, config.appIconImagePath);
    }
    if (config.appIconPath.empty() && config.appTargetPath.empty()) {
        return bitmap;
    }

    auto wic = CreateWicFactory();
    if (!wic) {
        return bitmap;
    }
    auto convertIcon = [&](HICON icon) {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> converted;
        Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
        if (icon && SUCCEEDED(wic->CreateBitmapFromHICON(icon, wicBitmap.GetAddressOf()))) {
            if (SUCCEEDED(wic->CreateFormatConverter(converter.GetAddressOf())) &&
                SUCCEEDED(converter->Initialize(
                    wicBitmap.Get(),
                    GUID_WICPixelFormat32bppPBGRA,
                    WICBitmapDitherTypeNone,
                    nullptr,
                    0.0,
                    WICBitmapPaletteTypeCustom))) {
                rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, converted.GetAddressOf());
            }
        }
        return converted;
    };
    auto loadShellIcon = [&](const std::wstring& path) {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> shellBitmap;
        Microsoft::WRL::ComPtr<IShellItem> item;
        Microsoft::WRL::ComPtr<IShellItemImageFactory> imageFactory;
        if (path.empty() ||
            FAILED(::SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.GetAddressOf()))) ||
            FAILED(item.As(&imageFactory))) {
            return shellBitmap;
        }

        HBITMAP hBitmap = nullptr;
        const SIZE desiredSize{ 256, 256 };
        if (FAILED(imageFactory->GetImage(desiredSize, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hBitmap)) || !hBitmap) {
            return shellBitmap;
        }
        Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
        if (SUCCEEDED(wic->CreateBitmapFromHBITMAP(hBitmap, nullptr, WICBitmapUseAlpha, wicBitmap.GetAddressOf())) &&
            SUCCEEDED(wic->CreateFormatConverter(converter.GetAddressOf())) &&
            SUCCEEDED(converter->Initialize(
                wicBitmap.Get(),
                GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone,
                nullptr,
                0.0,
                WICBitmapPaletteTypeCustom))) {
            rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, shellBitmap.GetAddressOf());
        }
        ::DeleteObject(hBitmap);
        return shellBitmap;
    };
    auto extractIcon = [&](const std::wstring& path, int index) {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> extractedBitmap;
        if (path.empty()) {
            return extractedBitmap;
        }
        HICON largeIcon = nullptr;
        HICON smallIcon = nullptr;
        const UINT count = ::ExtractIconExW(path.c_str(), index, &largeIcon, &smallIcon, 1);
        if (count > 0) {
            extractedBitmap = convertIcon(largeIcon ? largeIcon : smallIcon);
        }
        if (largeIcon) ::DestroyIcon(largeIcon);
        if (smallIcon) ::DestroyIcon(smallIcon);
        return extractedBitmap;
    };

    bitmap = extractIcon(config.appIconPath, config.appIconIndex);
    if (!bitmap && config.appTargetPath != config.appIconPath) {
        bitmap = extractIcon(config.appTargetPath, 0);
    }
    if (!bitmap && !config.appTargetPath.empty()) {
        SHFILEINFOW fileInfo{};
        if (::SHGetFileInfoW(config.appTargetPath.c_str(), 0, &fileInfo, sizeof(fileInfo), SHGFI_ICON | SHGFI_LARGEICON) &&
            fileInfo.hIcon) {
            bitmap = convertIcon(fileInfo.hIcon);
            ::DestroyIcon(fileInfo.hIcon);
        }
    }
    if (!bitmap) {
        bitmap = loadShellIcon(config.appTargetPath);
    }
    return bitmap;
}

void AppWidget::DrawAppCard(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwriteFactory,
    const D2D1_RECT_F& bounds,
    const ClockConfig& config,
    ID2D1Bitmap* icon,
    bool hovered,
    bool dragging,
    bool autoArrangeWarning
) {
    if (!rt) return;
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    const float side = std::min(width, height);
    const float minDim = side;
    if (minDim <= 8.0f) return;

    const float inset = std::clamp(minDim * 0.035f, 2.0f, 6.0f);
    const float centerX = (bounds.left + bounds.right) * 0.5f;
    const float centerY = (bounds.top + bounds.bottom) * 0.5f;
    const D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
        D2D1::RectF(centerX - side * 0.5f + inset, centerY - side * 0.5f + inset,
            centerX + side * 0.5f - inset, centerY + side * 0.5f - inset),
        minDim * 0.22f, minDim * 0.22f
    );

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> background, border, warning;
    rt->CreateSolidColorBrush(ClockWidget::RgbToColorF(config.appBackgroundRgb, std::clamp(config.opacity, 0.25f, 0.96f)), background.GetAddressOf());
    rt->CreateSolidColorBrush(
        D2D1::ColorF(0.92f, 0.94f, 0.98f, dragging ? 0.72f : (hovered ? 0.48f : 0.20f)),
        border.GetAddressOf()
    );
    rt->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.75f, 0.20f, 0.95f), warning.GetAddressOf());
    if (config.showBackground) {
        rt->FillRoundedRectangle(card, background.Get());
    }

    if (icon) {
        const D2D1_SIZE_F size = icon->GetSize();
        if (size.width > 0.0f && size.height > 0.0f) {
            const bool customImage = !config.appIconImagePath.empty();
            const float iconSide = side * 0.72f;
            const bool insetImage = customImage && config.appIconInset;
            const D2D1_RECT_F viewport = customImage && !insetImage
                ? card.rect
                : D2D1::RectF(centerX - iconSide * 0.5f, centerY - iconSide * 0.5f,
                    centerX + iconSide * 0.5f, centerY + iconSide * 0.5f);
            D2D1_RECT_F source = D2D1::RectF(0.0f, 0.0f, size.width, size.height);
            D2D1_RECT_F destination = viewport;
            const float imageAspect = size.width / size.height;
            const float viewportWidth = viewport.right - viewport.left;
            const float viewportHeight = viewport.bottom - viewport.top;
            const float viewportAspect = viewportWidth / viewportHeight;
            if (config.appIconFit == ImageFit::Contain) {
                if (imageAspect > viewportAspect) {
                    const float drawH = viewportWidth / imageAspect;
                    const float viewportCenterY = (viewport.top + viewport.bottom) * 0.5f;
                    destination.top = viewportCenterY - drawH * 0.5f;
                    destination.bottom = viewportCenterY + drawH * 0.5f;
                } else {
                    const float drawW = viewportHeight * imageAspect;
                    const float viewportCenterX = (viewport.left + viewport.right) * 0.5f;
                    destination.left = viewportCenterX - drawW * 0.5f;
                    destination.right = viewportCenterX + drawW * 0.5f;
                }
            } else if (config.appIconFit == ImageFit::Cover) {
                if (imageAspect > viewportAspect) {
                    const float sourceWidth = size.height * viewportAspect;
                    source.left = (size.width - sourceWidth) * 0.5f;
                    source.right = source.left + sourceWidth;
                } else if (imageAspect < viewportAspect) {
                    const float sourceHeight = size.width / viewportAspect;
                    source.top = (size.height - sourceHeight) * 0.5f;
                    source.bottom = source.top + sourceHeight;
                }
            }
            Microsoft::WRL::ComPtr<ID2D1Layer> imageLayer;
            Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> imageClip;
            Microsoft::WRL::ComPtr<ID2D1Factory> factory;
            bool clipped = false;
            rt->GetFactory(factory.GetAddressOf());
            if (customImage && !insetImage && factory &&
                SUCCEEDED(factory->CreateRoundedRectangleGeometry(card, imageClip.GetAddressOf())) &&
                SUCCEEDED(rt->CreateLayer(imageLayer.GetAddressOf()))) {
                rt->PushLayer(D2D1::LayerParameters(card.rect, imageClip.Get()), imageLayer.Get());
                clipped = true;
            }
            rt->DrawBitmap(icon, destination, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
            if (clipped) {
                rt->PopLayer();
            }
        }
    } else if (dwriteFactory) {
        Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
        if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, minDim * 0.20f, L"", format.GetAddressOf()))) {
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            rt->DrawText(
                config.appTargetPath.empty() ? L"+" : L"!",
                1, format.Get(),
                D2D1::RectF(card.rect.left, card.rect.top, card.rect.right, card.rect.bottom),
                border.Get()
            );
        }
    }

    if (config.showBorder) {
        rt->DrawRoundedRectangle(card, border.Get(), dragging ? 1.8f : (hovered ? 1.4f : 1.0f));
    }
    if (autoArrangeWarning) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(card.rect.right - inset * 1.5f, card.rect.bottom - inset * 1.5f), 3.5f, 3.5f), warning.Get());
    }
}

void AppWidget::OnWindowCreated() {
    ::DragAcceptFiles(hwnd(), TRUE);
}

void AppWidget::OnDeviceResourcesDiscarded() {
    icon_.Reset();
    cachedIconPath_.clear();
    cachedIconImagePath_.clear();
    cachedIconIndex_ = 0;
    cachedImageStamp_ = 0;
}

void AppWidget::SyncIcon(ID2D1RenderTarget* rt) {
    const std::uint64_t stamp = ImageWidget::GetFileStamp(config_.appIconImagePath);
    if (cachedIconPath_ == config_.appIconPath &&
        cachedIconImagePath_ == config_.appIconImagePath &&
        cachedIconIndex_ == config_.appIconIndex &&
        cachedImageStamp_ == stamp) {
        return;
    }
    cachedIconPath_ = config_.appIconPath;
    cachedIconImagePath_ = config_.appIconImagePath;
    cachedIconIndex_ = config_.appIconIndex;
    cachedImageStamp_ = stamp;
    icon_ = LoadIconBitmap(rt, config_);
}

void AppWidget::OnRender(ID2D1DCRenderTarget* rt, float width, float height) {
    SyncIcon(rt);
    DrawAppCard(rt, dwriteFactory(), D2D1::RectF(0.0f, 0.0f, width, height), config_, icon_.Get(),
        isHovered(), isDragging(), status_.autoArrangeEnabled);
}

void AppWidget::SetConfig(const ClockConfig& next, bool redraw) {
    config_ = next;
    if (redraw) Render();
}

void AppWidget::SetStatusInfo(ClockStatusInfo info) {
    const bool changed = status_.autoArrangeEnabled != info.autoArrangeEnabled;
    status_ = std::move(info);
    if (changed) Render();
}

void AppWidget::NotifyConfigChanged() {
    if (onConfigChanged_) onConfigChanged_(config_);
}

bool AppWidget::AcceptShortcut(const std::wstring& path) {
    ClockConfig updated = config_;
    std::wstring error;
    if (!ResolveShortcut(path, updated, &error)) {
        ::MessageBoxW(hwnd(), error.c_str(), L"VoidShell — acceso directo", MB_ICONWARNING | MB_OK);
        return false;
    }
    config_ = std::move(updated);
    OnDeviceResourcesDiscarded();
    Render();
    NotifyConfigChanged();
    return true;
}

void AppWidget::LaunchApp() {
    if (config_.appTargetPath.empty()) {
        ::MessageBoxW(hwnd(), L"Arrastra un acceso directo .lnk o un ejecutable .exe sobre este widget.", L"VoidShell", MB_ICONINFORMATION | MB_OK);
        return;
    }
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI;
    info.hwnd = hwnd();
    info.lpVerb = L"open";
    info.lpFile = config_.appTargetPath.c_str();
    info.lpParameters = config_.appArguments.empty() ? nullptr : config_.appArguments.c_str();
    info.lpDirectory = config_.appWorkingDirectory.empty() ? nullptr : config_.appWorkingDirectory.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!::ShellExecuteExW(&info)) {
        const DWORD error = ::GetLastError();
        wchar_t message[512]{};
        std::swprintf(message, 512, L"No se pudo abrir la aplicación (error %lu):\n%s", error, config_.appTargetPath.c_str());
        ::MessageBoxW(hwnd(), message, L"VoidShell", MB_ICONERROR | MB_OK);
    }
}

void AppWidget::OnClick(POINT) {
    LaunchApp();
}

void AppWidget::OnContextMenu(POINT screenPt) {
    HMENU menu = ::CreatePopupMenu();
    if (!menu) return;
    ::AppendMenuW(menu, MF_STRING, kCmdEditInManager, L"Editar en gestor de widgets...");
    ::AppendMenuW(menu, MF_STRING, kCmdPickShortcut, L"Elegir acceso directo...");
    ::AppendMenuW(menu, MF_STRING, kCmdPickIcon, L"Elegir icono personalizado...");
    ::AppendMenuW(menu, MF_STRING | (config_.appIconImagePath.empty() ? MF_GRAYED : 0), kCmdClearIcon, L"Usar icono de la aplicación");
    ::AppendMenuW(menu, MF_STRING | (config_.showBackground ? MF_CHECKED : 0), kCmdToggleBackground, L"Mostrar fondo");
    ::AppendMenuW(menu, MF_STRING, kCmdPickBackgroundColor, L"Color del fondo...");
    ::AppendMenuW(menu, MF_STRING | (config_.appIconInset ? MF_CHECKED : 0), kCmdToggleIconInset, L"Imagen personalizada centrada y pequeña");
    ::AppendMenuW(menu, MF_STRING | (config_.appIconFit == ImageFit::Cover ? MF_CHECKED : 0), kCmdFitCover, L"Imagen: Cubrir");
    ::AppendMenuW(menu, MF_STRING | (config_.appIconFit == ImageFit::Contain ? MF_CHECKED : 0), kCmdFitContain, L"Imagen: Contener");
    ::AppendMenuW(menu, MF_STRING | (config_.appIconFit == ImageFit::Stretch ? MF_CHECKED : 0), kCmdFitStretch, L"Imagen: Estirar");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdForceResolve, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopRight, L"Superior derecha");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapTopLeft, L"Superior izquierda");
    ::AppendMenuW(menu, MF_STRING, kCmdSnapBottomRight, L"Inferior derecha");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdRemoveWidget, L"Quitar este widget");
    ::AppendMenuW(menu, MF_STRING, kCmdExit, L"Salir de VoidShell");

    ::SetForegroundWindow(hwnd());
    const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        screenPt.x, screenPt.y, 0, hwnd(), nullptr);
    ::PostMessageW(hwnd(), WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    if (command == kCmdEditInManager) {
        if (onEdit_) onEdit_();
    } else if (command == kCmdPickShortcut) {
        std::wstring path;
        if (PickShortcutPath(hwnd(), path)) AcceptShortcut(path);
    } else if (command == kCmdPickIcon) {
        std::wstring path = config_.appIconImagePath;
        if (PickIconPath(hwnd(), path)) {
            config_.appIconImagePath = std::move(path);
            OnDeviceResourcesDiscarded();
            Render();
            NotifyConfigChanged();
        }
    } else if (command == kCmdClearIcon) {
        config_.appIconImagePath.clear();
        OnDeviceResourcesDiscarded();
        Render();
        NotifyConfigChanged();
    } else if (command == kCmdToggleBackground) {
        config_.showBackground = !config_.showBackground;
        Render();
        NotifyConfigChanged();
    } else if (command == kCmdPickBackgroundColor) {
        if (PickBackgroundColor(hwnd(), config_.appBackgroundRgb)) {
            Render();
            NotifyConfigChanged();
        }
    } else if (command == kCmdToggleIconInset) {
        config_.appIconInset = !config_.appIconInset;
        Render();
        NotifyConfigChanged();
    } else if (command >= kCmdFitCover && command <= kCmdFitStretch) {
        config_.appIconFit = static_cast<ImageFit>(command - kCmdFitCover);
        Render();
        NotifyConfigChanged();
    } else if (command == kCmdForceResolve) {
        if (onForceResolve_) onForceResolve_();
    } else if (command == kCmdSnapTopRight) {
        if (onPreset_) onPreset_(ClockSnapPreset::TopRight);
    } else if (command == kCmdSnapTopLeft) {
        if (onPreset_) onPreset_(ClockSnapPreset::TopLeft);
    } else if (command == kCmdSnapBottomRight) {
        if (onPreset_) onPreset_(ClockSnapPreset::BottomRight);
    } else if (command == kCmdRemoveWidget) {
        if (onRemove_) onRemove_();
    } else if (command == kCmdExit) {
        if (onExit_) onExit_();
    }
}

} // namespace voidshell
