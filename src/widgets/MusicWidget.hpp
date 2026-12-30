#pragma once

#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>

#include "core/MediaMonitor.hpp"
#include "ui/LayeredWidget.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp" // ClockSnapPreset, ClockStatusInfo

namespace voidshell {

struct MusicLayout {
    D2D1_RECT_F card{};
    D2D1_RECT_F art{};
    D2D1_RECT_F rightPanel{};
    D2D1_RECT_F progressTrack{};
    D2D1_RECT_F progressHit{};
    D2D1_RECT_F prevHit{};
    D2D1_RECT_F playPauseHit{};
    D2D1_RECT_F nextHit{};
    D2D1_RECT_F outputHit{};
    D2D1_RECT_F repeatHit{};
    D2D1_RECT_F likeHit{};
};

class MusicWidget final : public LayeredWidget {
public:
    using ActionCallback = std::function<void()>;
    using ConfigChangedCallback = std::function<void(const ClockConfig&)>;
    using PresetCallback = std::function<void(ClockSnapPreset)>;

    static constexpr UINT_PTR kMusicTimerId = 1101;

    MusicWidget(
        ID2D1Factory* d2dFactory,
        IDWriteFactory* dwriteFactory,
        ClockConfig config,
        MediaMonitor* mediaMonitor
    );

    static MusicLayout ComputeLayout(
        const D2D1_RECT_F& bounds,
        MusicStyle style,
        int gridCols = 0,
        int gridRows = 0
    ) noexcept;

    // Shared Direct2D renderer used on the desktop widget AND in the Widget Manager preview.
    static void DrawMusicCard(
        ID2D1RenderTarget* rt,
        IDWriteFactory* dwriteFactory,
        const D2D1_RECT_F& bounds,
        const ClockConfig& config,
        const MediaSnapshot& media,
        ID2D1Bitmap* artBitmap,
        ID2D1Bitmap* blurredArtBitmap,
        int hoverControl,
        bool hovered,
        bool dragging,
        bool autoArrangeWarning,
        float animPhase,
        bool liked = false,
        bool repeatOn = false
    );

    void StartMusicTimer() const noexcept;
    void StopMusicTimer() const noexcept;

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
    void OnClick(POINT clientPt) override;
    void OnPointerMove(POINT clientPt) override;
    void OnHoverChanged(bool hovered) override;
    void OnContextMenu(POINT screenPt) override;
    void OnTimer(UINT_PTR timerId) override;

private:
    enum ControlId : int {
        kCtrlNone = 0,
        kCtrlPrev = 1,
        kCtrlPlayPause = 2,
        kCtrlNext = 3,
        kCtrlSeek = 4,
        kCtrlOutput = 5,
        kCtrlRepeat = 6,
        kCtrlLike = 7,
        kCtrlSpotify = 8
    };

    int HitTestControl(POINT clientPt) const noexcept;
    void SyncArtBitmap(ID2D1RenderTarget* rt, const MediaSnapshot& meta);
    void NotifyConfigChanged();

    ClockConfig config_{};
    MediaMonitor* mediaMonitor_ = nullptr;
    ClockStatusInfo status_{};

    int hoverControl_ = kCtrlNone;
    float animPhase_ = 0.0f;
    bool liked_ = false;
    bool repeatOn_ = false;

    std::uint64_t cachedArtVersion_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> artBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> blurredArtBitmap_;

    ConfigChangedCallback onConfigChanged_;
    ActionCallback onEdit_;
    ActionCallback onRemove_;
    ActionCallback onForceResolve_;
    PresetCallback onPreset_;
    ActionCallback onExit_;
};

} // namespace voidshell
