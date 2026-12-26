#pragma once

#include <wrl/client.h>
#include <functional>
#include <string>

#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp"

namespace voidshell {

class ImageWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    ImageWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config);

    static void DrawImageCard(
        ID2D1RenderTarget* rt,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        ID2D1Bitmap* bitmap,
        bool hovered,
        bool dragging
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
    void OnDeviceResourcesDiscarded() override;
    void OnRender(ID2D1DCRenderTarget* rt, float width, float height) override;
    void OnContextMenu(POINT screenPt) override;

private:
    void LoadImage(ID2D1RenderTarget* rt);

    ClockConfig config_;
    ClockStatusInfo status_;
    std::wstring cachedPath_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;

    ConfigChangedCallback onConfigChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
