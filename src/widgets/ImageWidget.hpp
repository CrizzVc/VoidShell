#pragma once

#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>

#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp" // ClockSnapPreset, ClockStatusInfo

namespace voidshell {

class ImageWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    ImageWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config);

    // Decodes an image file (PNG/JPG/BMP/WEBP/GIF/TIFF/ICO...) through WIC to a Direct2D bitmap.
    static std::uint64_t GetFileStamp(const std::wstring& path);
    static Microsoft::WRL::ComPtr<ID2D1Bitmap> LoadBitmapFromFile(ID2D1RenderTarget* rt, const std::wstring& path);
    static bool PickImagePath(HWND owner, std::wstring& outPath);
    static std::wstring FileNameFromPath(const std::wstring& path);

    // Shared Direct2D renderer used both on the desktop widget and in the Widget Manager preview.
    static void DrawImageCard(
        ID2D1RenderTarget* rt,
        IDWriteFactory* dwriteFactory,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        ID2D1Bitmap* bitmap,
        bool hovered,
        bool dragging,
        bool autoArrangeWarning
    );

    const ClockConfig& config() const noexcept { return config_; }
    void SetConfig(const ClockConfig& next, bool redraw = true);
    void SetGridCell(int col, int row) noexcept {
        config_.gridCol = col;
        config_.gridRow = row;
    }

    void SetStatusInfo(ClockStatusInfo info);
    void SetConfigChangedCallback(ConfigChangedCallback cb) { onConfigChanged_ = std::move(cb); }
    void SetSizeChangedCallback(ConfigChangedCallback cb) { onSizeChanged_ = std::move(cb); }
    void SetEditCallback(ActionCallback cb) { onEdit_ = std::move(cb); }
    void SetRemoveCallback(ActionCallback cb) { onRemove_ = std::move(cb); }
    void SetForceResolveCallback(ActionCallback cb) { onForceResolve_ = std::move(cb); }
    void SetPresetCallback(PresetCallback cb) { onPreset_ = std::move(cb); }
    void SetExitCallback(ActionCallback cb) { onExit_ = std::move(cb); }

protected:
    void OnWindowCreated() override;
    void OnDeviceResourcesDiscarded() override;
    void OnRender(ID2D1DCRenderTarget* rt, float width, float height) override;
    void OnClick(POINT clientPt) override;
    void OnContextMenu(POINT screenPt) override;

private:
    void SyncBitmap(ID2D1RenderTarget* rt);
    void NotifyConfigChanged();

    ClockConfig config_{};
    ClockStatusInfo status_{};

    std::wstring cachedPath_;
    std::uint64_t cachedStamp_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;

    ConfigChangedCallback onConfigChanged_;
    ConfigChangedCallback onSizeChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
