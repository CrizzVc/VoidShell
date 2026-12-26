#pragma once

#include <wrl/client.h>
#include <functional>
#include <string>

#include "ui/LayeredWidget.hpp"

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
    int movedIcons = 0;
    bool autoArrangeEnabled = false;
    std::wstring hostClass;
};

class ClockWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    static constexpr int kGridCols = 2;
    static constexpr int kGridRows = 2;
    static constexpr UINT_PTR kClockTimerId = 1001;

    ClockWidget(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory);

    void StartClockTimer() const noexcept;
    void StopClockTimer() const noexcept;

    void SetUse24Hour(bool use24);
    bool use24Hour() const noexcept { return use24Hour_; }

    void SetStatusInfo(ClockStatusInfo info);
    void SetForceResolveCallback(ActionCallback cb) { onForceResolve_ = std::move(cb); }
    void SetPresetCallback(PresetCallback cb) { onPreset_ = std::move(cb); }
    void SetExitCallback(ActionCallback cb) { onExit_ = std::move(cb); }

protected:
    void OnDeviceResourcesCreated(ID2D1DCRenderTarget* rt) override;
    void OnDeviceResourcesDiscarded() override;
    void OnRender(ID2D1DCRenderTarget* rt, float width, float height) override;
    void OnClick(POINT clientPt) override;
    void OnContextMenu(POINT screenPt) override;
    void OnTimer(UINT_PTR timerId) override;

private:
    void EnsureTextFormats(float width, float height);
    void UpdateTimeStrings();

    bool use24Hour_ = true;
    int currentSecond_ = 0;
    std::wstring timeText_;
    std::wstring secondsText_;
    std::wstring amPmText_;
    std::wstring dateText_;

    float cachedFormatWidth_ = 0.0f;
    float cachedFormatHeight_ = 0.0f;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textPrimaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textSecondaryBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> warnBrush_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> timeFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> smallFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> dateFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> badgeFormat_;

    ClockStatusInfo status_{};
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
