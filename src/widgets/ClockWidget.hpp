#pragma once

#include <wrl/client.h>
#include <functional>
#include <string>

#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"

namespace voidshell {

enum class ClockSnapPreset {
    TopRight,
    TopLeft,
    BottomRight
};

struct ClockStatusInfo {
    int cellWidth = 0;
    int cellHeight = 0;
    int gridCol = 0;
    int gridRow = 0;
    int totalIcons = 0;
    bool autoArrangeEnabled = false;
    std::wstring hostClass;
};

struct ClockTimeSnapshot {
    int hour24 = 0;
    int minute = 0;
    int second = 0;
    std::wstring timeText;
    std::wstring hourText;
    std::wstring minuteText;
    std::wstring secondsText;
    std::wstring amPmText;
    std::wstring dateText;
};

class ClockWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    static constexpr UINT_PTR kClockTimerId = 1001;

    ClockWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, ClockConfig config);

    static ClockTimeSnapshot CaptureLocalTime(bool use24Hour);
    static D2D1_COLOR_F RgbToColorF(std::uint32_t rgb, float alpha = 1.0f) noexcept;

    // Shared Direct2D renderer used both on the desktop widget and in the Widget Manager preview.
    static void DrawClockCard(
        ID2D1RenderTarget* rt,
        IDWriteFactory* dwriteFactory,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        const ClockTimeSnapshot& time,
        bool hovered,
        bool dragging,
        bool autoArrangeWarning
    );

    void StartClockTimer() const noexcept;
    void StopClockTimer() const noexcept;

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
    void OnRender(ID2D1DCRenderTarget* rt, float width, float height) override;
    void OnClick(POINT clientPt) override;
    void OnContextMenu(POINT screenPt) override;
    void OnTimer(UINT_PTR timerId) override;

private:
    void NotifyConfigChanged();

    ClockConfig config_{};
    ClockTimeSnapshot timeSnapshot_{};
    ClockStatusInfo status_{};

    ConfigChangedCallback onConfigChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
