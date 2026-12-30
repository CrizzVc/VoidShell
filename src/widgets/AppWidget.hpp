#pragma once

#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>

#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp"

namespace voidshell {

class AppWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    AppWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config);

    static bool PickShortcutPath(HWND owner, std::wstring& outPath);
    static bool PickIconPath(HWND owner, std::wstring& outPath);
    static bool PickBackgroundColor(HWND owner, std::uint32_t& rgb);
    static bool ResolveShortcut(const std::wstring& path, ClockConfig& config, std::wstring* error = nullptr);
    static Microsoft::WRL::ComPtr<ID2D1Bitmap> LoadIconBitmap(ID2D1RenderTarget* rt, const ClockConfig& config);
    static void DrawAppCard(
        ID2D1RenderTarget* rt,
        IDWriteFactory* dwriteFactory,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        ID2D1Bitmap* icon,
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
    void SyncIcon(ID2D1RenderTarget* rt);
    void LaunchApp();
    void NotifyConfigChanged();
    bool AcceptShortcut(const std::wstring& path);

    ClockConfig config_{};
    ClockStatusInfo status_{};
    std::wstring cachedIconPath_;
    std::wstring cachedIconImagePath_;
    int cachedIconIndex_ = 0;
    std::uint64_t cachedImageStamp_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> icon_;

    ConfigChangedCallback onConfigChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
