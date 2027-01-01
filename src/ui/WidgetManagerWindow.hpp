#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/MediaMonitor.hpp"
#include "core/DesktopStore.hpp"
#include "widgets/ClockConfig.hpp"
#include "widgets/ClockWidget.hpp"
#include "widgets/CalendarWidget.hpp"
#include "widgets/AppWidget.hpp"
#include "widgets/ImageWidget.hpp"
#include "widgets/MusicWidget.hpp"

namespace voidshell {

struct ManagerDiagnostics {
    std::wstring hostClass;
    bool fixedSpacing = false;
    int cellWidth = 0;
    int cellHeight = 0;
    int iconCount = 0;
    bool autoArrangeEnabled = false;
    std::wstring configPath;
};

class WidgetManagerWindow {
public:
    enum class Page {
        Home,
        ActiveWidgets,
        Desktops,
        EditWidget,
        Settings
    };

    struct Callbacks {
        std::function<std::vector<ClockConfig>()> getWidgets;
        std::function<std::uint32_t(WidgetKind kind, ClockStyle initialStyle, MusicStyle initialMusicStyle)> onAddWidget;
        std::function<std::uint32_t(const std::wstring& imagePath)> onAddImageWidget;
        std::function<std::uint32_t(const std::wstring& shortcutPath)> onAddAppWidget;
        std::function<void(const ClockConfig& updated, bool sizeChanged)> onUpdateWidget;
        std::function<void(std::uint32_t id)> onRemoveWidget;
        std::function<void()> onRemoveAllWidgets;
        std::function<std::vector<DesktopDesign>()> getDesktopDesigns;
        std::function<bool(const std::wstring& name, std::wstring& error)> onSaveDesktop;
        std::function<bool(const std::wstring& name, std::wstring& error)> onApplyDesktop;
        std::function<bool(const std::wstring& name, const std::wstring& archivePath, std::wstring& error)> onExportDesktop;
        std::function<bool(const std::wstring& archivePath, std::wstring& error)> onImportDesktop;
        std::function<bool(const std::wstring& name, std::wstring& error)> onDeleteDesktop;
        std::function<void(std::uint32_t id, ClockSnapPreset preset)> onSnapWidget;
        std::function<void()> onResolveCollisions;
        std::function<void()> onOpenConfigFolder;
        std::function<void()> onHide;
        std::function<void()> onExitApp;
        std::function<SIZE()> getCellSize;
        std::function<void(bool)> onSetFixedSpacing;
        std::function<ManagerDiagnostics()> getDiagnostics;
        MediaMonitor* mediaMonitor = nullptr;
    };

    WidgetManagerWindow(ID2D1Factory* d2dFactory, IDWriteFactory* dwriteFactory, Callbacks callbacks);
    ~WidgetManagerWindow();

    WidgetManagerWindow(const WidgetManagerWindow&) = delete;
    WidgetManagerWindow& operator=(const WidgetManagerWindow&) = delete;

    bool Create(HINSTANCE hInstance, bool picker = false);
    void Destroy() noexcept;

    // If selectWidgetId != 0, navigates straight to EditWidget for that widget; otherwise opens Home (or keeps current).
    void ShowPicker(POINT anchor, std::uint32_t editId = 0, bool wallpapers = false);
    bool IsWallpaperPicker() const noexcept { return wallpaperPicker_; }
    void ReloadWallpapers();
    void Show(std::uint32_t selectWidgetId = 0);
    void Hide() const noexcept;
    void Refresh(std::uint32_t selectWidgetId = 0);
    bool IsVisible() const noexcept { return hwnd_ != nullptr && ::IsWindowVisible(hwnd_) != FALSE; }
    HWND hwnd() const noexcept { return hwnd_; }

private:
    enum class HitKind {
        None,
        PickerRow, PickerStyle, PickerClose,
        NavHome,
        NavActiveWidgets,
        NavDesktops,
        NavSettings,
        GoActiveWidgets,
        GoHome,
        BackToActive,
        WallpaperPrev,
        WallpaperNext,
        WallpaperSelectIndex,
        WallpaperApply,
        WallpaperPickFolder,
        HomeClockSelectStyle,
        AddWithStyle,
        AddMusicWidget,
        AddImageWidget,
        AddVolumeWidget,
        AddCalendarWidget,
        PickAppShortcut,
        PickAppIcon,
        PickAppBackground,
        AppIconFitOption,
        ToggleAppIconInset,
        ClearAppIcon,
        AddAppWidget,
        OpenEditWidget,
        DeleteWidget,
        StyleOption,
        MusicStyleOption,
        PickImage,
        ClearImage,
        ImageFitOption,
        AccentSwatch,
        PickAccentColor,
        PickClockBackground,
        PickClockBorder,
        PickClockFont,
        CycleClockBorderWidth,
        PickCalendarBackground,
        PickCalendarFont,
        OpacitySlider,
        SizeSlider,
        SizeColsSlider,
        SizeRowsSlider,
        ChooseIndicators,
        ChooseCity,
        Toggle24Hour,
        ToggleSeconds,
        ToggleDate,
        ToggleShowBorder,
        ToggleShowBackground,
        ToggleBlurBg,
        SnapPreset,
        RemoveSelected,
        ResolveCollisions,
        RemoveAllWidgets,
        SaveDesktop,
        ImportDesktop,
        ApplyDesktop,
        ExportDesktop,
        DeleteDesktop,
        CellSpacing,
        ToggleShellNew,
        OpenConfigFolder,
        ExitApp
    };

    struct HitRegion {
        D2D1_RECT_F rect{};
        HitKind kind = HitKind::None;
        std::uint32_t id = 0;
        int value = 0;
        std::wstring text;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureRenderTarget();
    void ReleaseRenderTarget() noexcept;
    void Render();

    void DrawTopNavBar(ID2D1HwndRenderTarget* rt, float w, std::size_t activeCount);
    void DrawWallpaperBanner(ID2D1HwndRenderTarget* rt, float left, float right, float y, float bannerH);
    void DrawHomePage(ID2D1HwndRenderTarget* rt, float x0, float w, float h, const ClockTimeSnapshot& time, const MediaSnapshot& media);
    void DrawActiveWidgetsPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h, const std::vector<ClockConfig>& widgets, const ClockTimeSnapshot& time, const MediaSnapshot& media);
    void DrawDesktopsPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h);
    void DrawEditWidgetPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h, const ClockConfig& selected, const ClockTimeSnapshot& time, const MediaSnapshot& media);
    void DrawSettingsPage(ID2D1HwndRenderTarget* rt, float x0, float w, float h, std::size_t activeCount);
    void SyncPreviewArtBitmap(ID2D1RenderTarget* rt, const MediaSnapshot& meta);

    void RefreshWallpapers(bool preserveSelection = true);
    void NavigateWallpaper(int delta);
    void SelectWallpaperIndex(int index);
    bool ApplySelectedWallpaper();
    void PickWallpaperFolder();
    void LoadWallpaperFolder();
    void SaveWallpaperFolder() const;

    void DrawHomeIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush);
    void DrawGridIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush);
    void DrawSettingsIcon(ID2D1RenderTarget* rt, float cx, float cy, ID2D1Brush* brush);

    D2D1_POINT_2F PixelsToDips(int px, int py) const noexcept;
    void UpdateHover(D2D1_POINT_2F pt);
    void HandleClick(D2D1_POINT_2F pt);
    void ApplyOpacityAt(float dipX);
    void ApplyDiscreteSliderAt(HitKind kind, float dipX);
    void DrawDiscreteSlider(
        ID2D1RenderTarget* rt,
        const D2D1_RECT_F& area,
        int minValue,
        int maxValue,
        int value,
        const wchar_t* title,
        const std::wstring& valueLabel,
        const std::wstring& bubbleLabel,
        ID2D1Brush* accentBrush,
        ID2D1Brush* textMain,
        ID2D1Brush* textSub,
        IDWriteTextFormat* sectionFmt,
        IDWriteTextFormat* valueFmt,
        HitKind hitKind,
        std::uint32_t widgetId
    );
    void SetPage(Page page);

    const HitRegion* HitTest(D2D1_POINT_2F pt) const noexcept;
    static bool PtInRectF(const D2D1_RECT_F& r, D2D1_POINT_2F pt) noexcept;

    ID2D1Factory* d2dFactory_ = nullptr;
    IDWriteFactory* dwriteFactory_ = nullptr;
    Callbacks callbacks_;

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    HWND hwnd_ = nullptr;

    bool wallpaperPicker_ = false;
    int wallpaperFirst_ = 0;
    int wallpaperRows_ = 1;
    void DrawWallpaperPicker(float width, float height, float offset);
    void FocusWallpaper(int index);
    void ConfirmWallpaper();
    void DrawPicker(float width, float height, const ClockTimeSnapshot&, const MediaSnapshot&);
    void PickWidget();
    void FocusRow(int index);
    void CycleVariant(int delta);
    static constexpr UINT_PTR kPickerAnimationTimer = 3003;
    ULONGLONG pickerStarted_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Layer> pickerLayer_;
    bool quick_ = false;
    bool pickingFile_ = false;
    int focusRow_ = 0;
    int variant_[2]{};
    D2D1_RECT_F pickerBounds_{};
    Page page_ = Page::Home;
    std::uint32_t selectedId_ = 0;
    float scrollY_ = 0.0f;
    float maxScrollY_ = 0.0f;

    std::vector<HitRegion> hitRegions_;
    HitKind hoveredKind_ = HitKind::None;
    std::uint32_t hoveredId_ = 0;
    int hoveredValue_ = 0;
    bool trackingMouseLeave_ = false;
    bool draggingOpacity_ = false;
    HitKind draggingSlider_ = HitKind::None;
    D2D1_RECT_F opacityTrackRect_{};
    D2D1_RECT_F sizeTrackRect_{};
    D2D1_RECT_F colsTrackRect_{};
    D2D1_RECT_F rowsTrackRect_{};
    int sizeTrackSteps_ = 0;
    int colsTrackSteps_ = 0;
    int rowsTrackSteps_ = 0;

    std::uint64_t previewArtVersion_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> previewArtBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> previewBlurredBitmap_;

    struct PreviewImageEntry {
        std::uint64_t stamp = 0;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    };
    std::unordered_map<std::wstring, PreviewImageEntry> previewImageCache_;

    struct PreviewAppIconEntry {
        std::wstring key;
        std::uint64_t stamp = 0;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    };
    std::unordered_map<std::uint32_t, PreviewAppIconEntry> previewAppIconCache_;

    struct WallpaperEntry {
        std::wstring path;
        std::wstring title;
        std::wstring subtitle;
        bool isCustom = false;
    };
    std::vector<WallpaperEntry> wallpapers_;
    std::wstring wallpaperFolder_;
    std::wstring currentWallpaperPath_;
    int wallpaperIndex_ = 0;
    int prevWallpaperIndex_ = 0;
    float wallpaperSlideOffset_ = 0.0f;
    bool wallpapersLoaded_ = false;
    bool wallpaperFolderLoaded_ = false;
    D2D1_RECT_F bannerRect_{};
    D2D1_POINT_2F lastMouseDip_{};

    ClockStyle homeClockStyle_ = ClockStyle::Minimal;
    MusicStyle homeMusicStyle_ = MusicStyle::ClassicDark;

    ID2D1Bitmap* GetPreviewImageBitmap(ID2D1RenderTarget* rt, const std::wstring& path);
    ID2D1Bitmap* GetPreviewAppIconBitmap(ID2D1RenderTarget* rt, const ClockConfig& cfg);

    static constexpr UINT_PTR kPreviewTimerId = 3001;
    static constexpr UINT_PTR kSlideTimerId = 3002;
};

} // namespace voidshell
