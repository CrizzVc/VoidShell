#pragma once

#include <wrl/client.h>

#include <functional>

#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp"

namespace voidshell {

class CalendarWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    static constexpr UINT_PTR kCalendarTimerId = 1002;

    CalendarWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config);

    static void DrawCalendarCard(
        ID2D1RenderTarget* rt,
        IDWriteFactory* dwriteFactory,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        bool hovered,
        bool dragging,
        bool autoArrangeWarning,
        int monthOffset = 0
    );

    void StartCalendarTimer() const noexcept;
    void StopCalendarTimer() const noexcept;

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
    void OnRender(ID2D1DCRenderTarget* rt, float width, float height) override;
    void OnClick(POINT clientPt) override;
    void OnContextMenu(POINT screenPt) override;
    void OnTimer(UINT_PTR timerId) override;

private:
    void NotifyConfigChanged();

    ClockConfig config_{};
    ClockStatusInfo status_{};
    int monthOffset_ = 0;

    ConfigChangedCallback onConfigChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
