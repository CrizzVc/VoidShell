#include "app/VoidShellApp.hpp"
#include "core/ShellNew.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/DesktopStore.hpp"
#include "core/ConfigStore.hpp"

namespace voidshell {

namespace {

enum TrayMenuCmd : UINT {
    kTrayOpenManager = 1,
    kTrayAddClock = 2,
    kTrayAddMusic = 3,
    kTrayResolveCollisions = 4,
    kTrayRemoveAll = 5,
    kTrayExit = 6,
    kTrayAddImage = 7,
    kTrayAddApp = 8
};

std::wstring GetWindowClassText(HWND hwnd) {
    if (hwnd == nullptr) {
        return L"(null)";
    }
    wchar_t buf[128]{};
    ::GetClassNameW(hwnd, buf, static_cast<int>(sizeof(buf) / sizeof(wchar_t)));
    return buf;
}

} // namespace

VoidShellApp::VoidShellApp(HINSTANCE hInstance) : hInstance_(hInstance) {}

VoidShellApp::~VoidShellApp() {
    watcher_.Stop();
    mediaMonitor_.Stop();
    for (auto& w : widgets_) {
        w.StopAndDestroy();
    }
    widgets_.clear();
    picker_.reset();
    if (manager_) {
        manager_->Destroy();
        manager_.reset();
    }
    trayIcon_.Destroy();
    if (hostHwnd_ != nullptr) {
        ::DestroyWindow(hostHwnd_);
        hostHwnd_ = nullptr;
    }
}

bool VoidShellApp::CreateHostWindow() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &VoidShellApp::HostWndProc;
    wc.hInstance = hInstance_;
    wc.lpszClassName = L"VoidShell_HostWindow";

    if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    hostHwnd_ = ::CreateWindowExW(
        WS_EX_TOOLWINDOW,
        wc.lpszClassName,
        L"VoidShell Host",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr,
        nullptr,
        hInstance_,
        this
    );
    return hostHwnd_ != nullptr;
}

bool VoidShellApp::Initialize(bool picking) {
    taskbarCreatedMsg_ = ::RegisterWindowMessageW(L"TaskbarCreated");

    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(::DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }

    if (!CreateHostWindow()) {
        return false;
    }

    // Start GSMTC media watcher in a background MTA thread.
    mediaMonitor_.Start();

    // Always create the tray icon first so VoidShell stays open even with 0 active widgets.
    trayIcon_.Create(hostHwnd_, WM_TRAY_ICON, L"VoidShell — Iniciando...");

    if (desktopHost_.Locate()) {
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
        watcher_.Start(
            desktopHost_.handles().explorerPid,
            desktopHost_.handles().listView,
            hostHwnd_,
            WM_DESKTOP_ICON_EVENT
        );
    }

    WidgetManagerWindow::Callbacks cbs{};
    cbs.getWidgets = [this]() { return GetWidgetConfigs(); };
    cbs.onAddWidget = [this](WidgetKind kind, ClockStyle style, MusicStyle musicStyle) {
        return AddNewWidget(kind, style, musicStyle);
    };
    cbs.onAddImageWidget = [this](const std::wstring& imagePath) {
        return AddNewImageWidget(imagePath);
    };
    cbs.onAddAppWidget = [this](const std::wstring& shortcutPath) {
        return AddNewAppWidget(shortcutPath);
    };
    cbs.onUpdateWidget = [this](const ClockConfig& cfg, bool sizeChanged) { UpdateWidgetConfig(cfg, sizeChanged); };
    cbs.onRemoveWidget = [this](std::uint32_t id) { RemoveWidget(id); };
    cbs.onRemoveAllWidgets = [this]() { RemoveAllWidgets(); };
    cbs.getDesktopDesigns = []() { return DesktopStore::List(); };
    cbs.onSaveDesktop = [this](const std::wstring& name, std::wstring& error) {
        return DesktopStore::Save(name, GetWidgetConfigs(), error);
    };
    cbs.onApplyDesktop = [this](const std::wstring& name, std::wstring& error) {
        return ApplyDesktop(name, error);
    };
    cbs.onExportDesktop = [](const std::wstring& name, const std::wstring& path, std::wstring& error) {
        return DesktopStore::Export(name, path, error);
    };
    cbs.onImportDesktop = [](const std::wstring& path, std::wstring& error) {
        return DesktopStore::Import(path, error);
    };
    cbs.onDeleteDesktop = [](const std::wstring& name, std::wstring& error) {
        return DesktopStore::Delete(name, error);
    };
    cbs.onSnapWidget = [this](std::uint32_t id, ClockSnapPreset preset) { SnapWidget(id, preset); };
    cbs.onResolveCollisions = [this]() {
        grid_.RefreshMetrics();
        RunUnifiedCollisionPass();
    };
    cbs.onOpenConfigFolder = []() {
        const std::filesystem::path dir = std::filesystem::path(ConfigStore::GetConfigFilePath()).parent_path();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        ::ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    cbs.onExitApp = []() {
        ::PostQuitMessage(0);
    };
    cbs.getCellSize = [this]() {
        return SIZE{ grid_.metrics().cellWidth, grid_.metrics().cellHeight };
    };
    cbs.onSetFixedSpacing = [this](bool fixed) {
        if (grid_.fixedSpacing() == fixed) return;
        grid_.RefreshMetrics();
        grid_.SetFixedSpacing(fixed);
        if (desktopHost_.IsAlive()) {
            std::vector<RECT> placed;
            for (auto& w : widgets_) {
                const auto& cfg = w.config();
                const auto cell = grid_.FindFreeCellSpan({cfg.gridCol, cfg.gridRow},
                    cfg.gridCols, cfg.gridRows, placed, false);
                ApplyWidgetPlacement(&w, cell, false);
                placed.push_back(grid_.CellSpanToRect(cell, cfg.gridCols, cfg.gridRows));
            }
            RunUnifiedCollisionPass();
        }
        SaveConfig();
    };
    cbs.getDiagnostics = [this]() {
        ManagerDiagnostics d{};
        d.fixedSpacing = grid_.fixedSpacing();
        if (desktopHost_.IsAlive()) {
            d.hostClass = GetWindowClassText(desktopHost_.handles().hostParent);
            d.cellWidth = grid_.nativeMetrics().cellWidth;
            d.cellHeight = grid_.nativeMetrics().cellHeight;
            d.iconCount = static_cast<int>(grid_.ReadIcons().size());
            d.autoArrangeEnabled = grid_.IsAutoArrangeEnabled();
        }
        d.configPath = ConfigStore::GetConfigFilePath();
        return d;
    };
    cbs.mediaMonitor = &mediaMonitor_;
    auto quick = cbs;
    quick.onHide = [this]() {
        pickerPending_ = false;
        if (picker_ && picker_->IsWallpaperPicker() && manager_) manager_->ReloadWallpapers();
    };
    picker_ = std::make_unique<WidgetManagerWindow>(d2dFactory_.Get(), dwriteFactory_.Get(), std::move(quick));

    manager_ = std::make_unique<WidgetManagerWindow>(d2dFactory_.Get(), dwriteFactory_.Get(), std::move(cbs));
    manager_->Create(hInstance_);

    pickerPending_ = picking;
    LoadInitialWidgets();
    UpdateTrayTooltip();

    return true;
}

int VoidShellApp::Run() {
    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    watcher_.Stop();
    mediaMonitor_.Stop();
    for (auto& w : widgets_) {
        w.StopAndDestroy();
    }
    widgets_.clear();
    trayIcon_.Destroy();
    return static_cast<int>(msg.wParam);
}

void VoidShellApp::LoadInitialWidgets() {
    std::vector<ClockConfig> loaded;
    std::uint32_t loadedNextId = 1;
    bool fixedSpacing = false;
    const bool hadFile = ConfigStore::Load(loaded, loadedNextId, &fixedSpacing);
    grid_.SetFixedSpacing(fixedSpacing);

    if (hadFile) {
        nextWidgetId_ = std::max<std::uint32_t>(1, loadedNextId);
        if (desktopHost_.IsAlive()) {
            for (const auto& cfg : loaded) {
                SpawnWidget(cfg, false);
            }
            if (!widgets_.empty()) {
                RunUnifiedCollisionPass();
            }
        }
        return;
    }

    if (pickerPending_) return;
    // First launch: place a default 2x2 minimalist clock at the top-right corner.
    ClockConfig first{};
    first.id = nextWidgetId_++;
    first.kind = WidgetKind::Clock;
    first.name = L"Reloj 1";
    first.style = ClockStyle::Minimal;
    first.accentRgb = kAccentPalette[0].rgb;
    first.opacity = 0.72f;
    first.gridCols = 2;
    first.gridRows = 2;

    if (desktopHost_.IsAlive()) {
        const auto cell = ComputePresetCell(ClockSnapPreset::TopRight, first.gridCols, first.gridRows);
        first.gridCol = cell.col;
        first.gridRow = cell.row;
        first.hasSavedPosition = true;
        SpawnWidget(first, true);
    }
    SaveConfig();
}

void VoidShellApp::SaveConfig() const {
    ConfigStore::Save(GetWidgetConfigs(), nextWidgetId_, grid_.fixedSpacing());
}

void VoidShellApp::UpdateTrayTooltip() {
    wchar_t tip[128]{};
    if (widgets_.empty()) {
        std::swprintf(tip, 128, L"VoidShell — Sin widgets activos (click para abrir)");
    } else if (widgets_.size() == 1) {
        std::swprintf(tip, 128, L"VoidShell — 1 widget activo");
    } else {
        std::swprintf(tip, 128, L"VoidShell — %zu widgets activos", widgets_.size());
    }
    trayIcon_.UpdateTooltip(tip);
}

VoidShellApp::ActiveWidgetEntry* VoidShellApp::FindWidget(std::uint32_t id) noexcept {
    for (auto& w : widgets_) {
        if (w.config().id == id) {
            return &w;
        }
    }
    return nullptr;
}

std::vector<ClockConfig> VoidShellApp::GetWidgetConfigs() const {
    std::vector<ClockConfig> out;
    out.reserve(widgets_.size());
    for (const auto& w : widgets_) {
        out.push_back(w.config());
    }
    return out;
}

std::vector<RECT> VoidShellApp::CollectProtectedRects(std::uint32_t excludeId) const {
    std::vector<RECT> rects;
    rects.reserve(widgets_.size());
    for (const auto& w : widgets_) {
        const auto& cfg = w.config();
        if (excludeId != 0 && cfg.id == excludeId) {
            continue;
        }
        rects.push_back(grid_.CellSpanToRect({ cfg.gridCol, cfg.gridRow }, cfg.gridCols, cfg.gridRows));
    }
    return rects;
}

CellCoord VoidShellApp::ComputePresetCell(ClockSnapPreset preset, int cols, int rows) const noexcept {
    const auto& m = grid_.metrics();
    switch (preset) {
    case ClockSnapPreset::TopLeft:
        return grid_.ClampCellSpan({ m.minCol, m.minRow }, cols, rows);
    case ClockSnapPreset::BottomRight:
        return grid_.ClampCellSpan({ m.maxCol - cols + 1, m.maxRow - rows + 1 }, cols, rows);
    case ClockSnapPreset::TopRight:
    default:
        return grid_.ClampCellSpan({ m.maxCol - cols + 1, m.minRow }, cols, rows);
    }
}

bool VoidShellApp::SpawnWidget(const ClockConfig& config, bool resolveCollisions) {
    if (!desktopHost_.IsAlive()) {
        if (!desktopHost_.Locate()) {
            return false;
        }
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
    }

    const RECT lvRect = grid_.CellSpanToRect({ config.gridCol, config.gridRow }, config.gridCols, config.gridRows);
    const RECT parentRect = desktopHost_.ListViewToDefView(lvRect);
    const int initW = parentRect.right - parentRect.left;
    const int initH = parentRect.bottom - parentRect.top;

    wchar_t wndTitle[96]{};
    std::swprintf(wndTitle, 96, L"VoidShell %s", config.name.c_str());

    const std::uint32_t widgetId = config.id;
    auto onMove = [this, widgetId](POINT newTopLeftInParent, bool finishedDrag) {
        if (!finishedDrag) {
            return;
        }
        ActiveWidgetEntry* e = FindWidget(widgetId);
        if (e == nullptr) {
            return;
        }
        const RECT tmpParent{ newTopLeftInParent.x, newTopLeftInParent.y, newTopLeftInParent.x + 1, newTopLeftInParent.y + 1 };
        const RECT tmpLv = desktopHost_.DefViewToListView(tmpParent);
        const auto snapped = grid_.PointToCell({ tmpLv.left, tmpLv.top });
        ApplyWidgetPlacement(e, snapped, true);
        SaveConfig();
    };

    ActiveWidgetEntry entry{};

    if (config.kind == WidgetKind::Music) {
        auto music = std::make_unique<MusicWidget>(d2dFactory_.Get(), dwriteFactory_.Get(), config, &mediaMonitor_);
        if (!music->Create(hInstance_, L"VoidShell_MusicWidget", wndTitle, initW, initH)) {
            return false;
        }
        if (!desktopHost_.AnchorWidget(music->hwnd())) {
            music->Destroy();
            return false;
        }
        music->SetMoveCallback(onMove);
        music->SetConfigChangedCallback([this](const ClockConfig& /*cfg*/) {
            SaveConfig();
            if (manager_ && manager_->IsVisible()) {
                manager_->Refresh();
            }
        });
        music->SetEditCallback([this, widgetId]() { OpenManager(widgetId); });
        music->SetRemoveCallback([this, widgetId]() {
            ::PostMessageW(hostHwnd_, WM_REMOVE_WIDGET_ASYNC, static_cast<WPARAM>(widgetId), 0);
        });
        music->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            RunUnifiedCollisionPass();
        });
        music->SetPresetCallback([this, widgetId](ClockSnapPreset preset) {
            SnapWidget(widgetId, preset);
        });
        music->SetExitCallback([]() { ::PostQuitMessage(0); });
        entry.music = std::move(music);
    } else if (config.kind == WidgetKind::Calendar) {
        auto calendar = std::make_unique<CalendarWidget>(d2dFactory_.Get(), dwriteFactory_.Get(), config);
        if (!calendar->Create(hInstance_, L"VoidShell_CalendarWidget", wndTitle, initW, initH)) {
            return false;
        }
        if (!desktopHost_.AnchorWidget(calendar->hwnd())) {
            calendar->Destroy();
            return false;
        }
        calendar->SetMoveCallback(onMove);
        calendar->SetConfigChangedCallback([this](const ClockConfig& /*cfg*/) {
            SaveConfig();
            if (manager_ && manager_->IsVisible()) {
                manager_->Refresh();
            }
        });
        calendar->SetEditCallback([this, widgetId]() { OpenManager(widgetId); });
        calendar->SetRemoveCallback([this, widgetId]() {
            ::PostMessageW(hostHwnd_, WM_REMOVE_WIDGET_ASYNC, static_cast<WPARAM>(widgetId), 0);
        });
        calendar->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            RunUnifiedCollisionPass();
        });
        calendar->SetPresetCallback([this, widgetId](ClockSnapPreset preset) {
            SnapWidget(widgetId, preset);
        });
        calendar->SetExitCallback([]() { ::PostQuitMessage(0); });
        entry.calendar = std::move(calendar);
    } else if (config.kind == WidgetKind::App) {
        auto app = std::make_unique<AppWidget>(d2dFactory_.Get(), dwriteFactory_.Get(), config);
        if (!app->Create(hInstance_, L"VoidShell_AppWidget", wndTitle, initW, initH)) {
            return false;
        }
        if (!desktopHost_.AnchorWidget(app->hwnd())) {
            app->Destroy();
            return false;
        }
        app->SetMoveCallback(onMove);
        app->SetConfigChangedCallback([this](const ClockConfig&) {
            SaveConfig();
            if (manager_ && manager_->IsVisible()) {
                manager_->Refresh();
            }
        });
        app->SetEditCallback([this, widgetId]() { OpenManager(widgetId); });
        app->SetRemoveCallback([this, widgetId]() {
            ::PostMessageW(hostHwnd_, WM_REMOVE_WIDGET_ASYNC, static_cast<WPARAM>(widgetId), 0);
        });
        app->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            RunUnifiedCollisionPass();
        });
        app->SetPresetCallback([this, widgetId](ClockSnapPreset preset) {
            SnapWidget(widgetId, preset);
        });
        app->SetExitCallback([]() { ::PostQuitMessage(0); });
        entry.app = std::move(app);
    } else if (config.kind == WidgetKind::Image) {
        auto image = std::make_unique<ImageWidget>(d2dFactory_.Get(), dwriteFactory_.Get(), config);
        if (!image->Create(hInstance_, L"VoidShell_ImageWidget", wndTitle, initW, initH)) {
            return false;
        }
        if (!desktopHost_.AnchorWidget(image->hwnd())) {
            image->Destroy();
            return false;
        }
        image->SetMoveCallback(onMove);
        image->SetConfigChangedCallback([this](const ClockConfig& /*cfg*/) {
            SaveConfig();
            if (manager_ && manager_->IsVisible()) {
                manager_->Refresh();
            }
        });
        image->SetSizeChangedCallback([this](const ClockConfig& cfg) {
            UpdateWidgetConfig(cfg, true);
        });
        image->SetEditCallback([this, widgetId]() { OpenManager(widgetId); });
        image->SetRemoveCallback([this, widgetId]() {
            ::PostMessageW(hostHwnd_, WM_REMOVE_WIDGET_ASYNC, static_cast<WPARAM>(widgetId), 0);
        });
        image->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            RunUnifiedCollisionPass();
        });
        image->SetPresetCallback([this, widgetId](ClockSnapPreset preset) {
            SnapWidget(widgetId, preset);
        });
        image->SetExitCallback([]() { ::PostQuitMessage(0); });
        entry.image = std::move(image);
    } else {
        auto clock = std::make_unique<ClockWidget>(d2dFactory_.Get(), dwriteFactory_.Get(), config);
        if (!clock->Create(hInstance_, L"VoidShell_ClockWidget", wndTitle, initW, initH)) {
            return false;
        }
        if (!desktopHost_.AnchorWidget(clock->hwnd())) {
            clock->Destroy();
            return false;
        }
        clock->SetMoveCallback(onMove);
        clock->SetConfigChangedCallback([this](const ClockConfig& /*cfg*/) {
            SaveConfig();
            if (manager_ && manager_->IsVisible()) {
                manager_->Refresh();
            }
        });
        clock->SetEditCallback([this, widgetId]() { OpenManager(widgetId); });
        clock->SetRemoveCallback([this, widgetId]() {
            ::PostMessageW(hostHwnd_, WM_REMOVE_WIDGET_ASYNC, static_cast<WPARAM>(widgetId), 0);
        });
        clock->SetForceResolveCallback([this]() {
            grid_.RefreshMetrics();
            RunUnifiedCollisionPass();
        });
        clock->SetPresetCallback([this, widgetId](ClockSnapPreset preset) {
            SnapWidget(widgetId, preset);
        });
        clock->SetExitCallback([]() { ::PostQuitMessage(0); });
        entry.clock = std::move(clock);
    }

    widgets_.push_back(std::move(entry));
    ActiveWidgetEntry* raw = &widgets_.back();

    ApplyWidgetPlacement(raw, { config.gridCol, config.gridRow }, resolveCollisions);
    raw->base()->ShowInactive();
    if (raw->clock) raw->clock->StartClockTimer();
    if (raw->music) raw->music->StartMusicTimer();

    return true;
}

std::uint32_t VoidShellApp::AddNewWidget(WidgetKind kind, ClockStyle initialStyle, MusicStyle initialMusicStyle) {
    if (kind == WidgetKind::Image) {
        return AddNewImageWidget(L"");
    }
    if (kind == WidgetKind::App) {
        return AddNewAppWidget(L"");
    }
    if (!desktopHost_.IsAlive()) {
        if (!desktopHost_.Locate()) {
            ::MessageBoxW(
                manager_ && manager_->IsVisible() ? manager_->hwnd() : nullptr,
                L"No se encontró SHELLDLL_DefView / SysListView32 en explorer.exe.",
                L"VoidShell",
                MB_ICONWARNING | MB_OK
            );
            return 0;
        }
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
        watcher_.Start(
            desktopHost_.handles().explorerPid,
            desktopHost_.handles().listView,
            hostHwnd_,
            WM_DESKTOP_ICON_EVENT
        );
    }

    auto cfg = NewPanelConfig(nextWidgetId_++, kind, initialStyle, initialMusicStyle);
    cfg.hasSavedPosition = true;

    const auto existingRects = CollectProtectedRects();
    const CellCoord preferred = PreferredCell(cfg);
    const CellCoord cell = grid_.FindFreeCellSpan(preferred, cfg.gridCols, cfg.gridRows, existingRects);
    cfg.gridCol = cell.col;
    cfg.gridRow = cell.row;

    if (SpawnWidget(cfg, true)) {
        SaveConfig();
        UpdateTrayTooltip();
        if (manager_) {
            manager_->Refresh(cfg.id);
        }
        return cfg.id;
    }
    return 0;
}

std::uint32_t VoidShellApp::AddNewImageWidget(const std::wstring& imagePath) {
    if (!desktopHost_.IsAlive()) {
        if (!desktopHost_.Locate()) {
            ::MessageBoxW(
                manager_ && manager_->IsVisible() ? manager_->hwnd() : nullptr,
                L"No se encontró SHELLDLL_DefView / SysListView32 en explorer.exe.",
                L"VoidShell",
                MB_ICONWARNING | MB_OK
            );
            return 0;
        }
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
        watcher_.Start(
            desktopHost_.handles().explorerPid,
            desktopHost_.handles().listView,
            hostHwnd_,
            WM_DESKTOP_ICON_EVENT
        );
    }

    ClockConfig cfg{};
    cfg.id = nextWidgetId_++;
    cfg.kind = WidgetKind::Image;
    wchar_t nameBuf[64]{};
    std::swprintf(nameBuf, 64, L"Imagen %u", cfg.id);
    cfg.name = nameBuf;
    cfg.opacity = 0.96f;
    cfg.gridCols = 2;
    cfg.gridRows = 2;
    cfg.imagePath = imagePath;
    cfg.imageFit = ImageFit::Cover;
    cfg.hasSavedPosition = true;

    const auto existingRects = CollectProtectedRects();
    const CellCoord preferred = PreferredCell(cfg);
    const CellCoord cell = grid_.FindFreeCellSpan(preferred, cfg.gridCols, cfg.gridRows, existingRects);
    cfg.gridCol = cell.col;
    cfg.gridRow = cell.row;

    if (SpawnWidget(cfg, true)) {
        SaveConfig();
        UpdateTrayTooltip();
        if (manager_) {
            manager_->Refresh(cfg.id);
        }
        return cfg.id;
    }
    return 0;
}

std::uint32_t VoidShellApp::AddNewAppWidget(const std::wstring& shortcutPath) {
    if (!desktopHost_.IsAlive()) {
        if (!desktopHost_.Locate()) {
            ::MessageBoxW(
                manager_ && manager_->IsVisible() ? manager_->hwnd() : nullptr,
                L"No se encontró SHELLDLL_DefView / SysListView32 en explorer.exe.",
                L"VoidShell",
                MB_ICONWARNING | MB_OK
            );
            return 0;
        }
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
        watcher_.Start(
            desktopHost_.handles().explorerPid,
            desktopHost_.handles().listView,
            hostHwnd_,
            WM_DESKTOP_ICON_EVENT
        );
    }

    ClockConfig cfg{};
    cfg.id = nextWidgetId_++;
    cfg.kind = WidgetKind::App;
    cfg.name = L"App";
    cfg.opacity = 0.72f;
    cfg.gridCols = 1;
    cfg.gridRows = 1;
    cfg.showBorder = false;
    cfg.hasSavedPosition = true;
    if (!shortcutPath.empty()) {
        std::wstring error;
        if (!AppWidget::ResolveShortcut(shortcutPath, cfg, &error)) {
            ::MessageBoxW(manager_ && manager_->IsVisible() ? manager_->hwnd() : nullptr,
                error.c_str(), L"VoidShell — acceso directo", MB_ICONWARNING | MB_OK);
            return 0;
        }
    }

    const auto existingRects = CollectProtectedRects();
    const CellCoord preferred = PreferredCell(cfg);
    const CellCoord cell = grid_.FindFreeCellSpan(preferred, cfg.gridCols, cfg.gridRows, existingRects);
    cfg.gridCol = cell.col;
    cfg.gridRow = cell.row;

    if (SpawnWidget(cfg, true)) {
        SaveConfig();
        UpdateTrayTooltip();
        if (manager_) {
            manager_->Refresh(cfg.id);
        }
        return cfg.id;
    }
    return 0;
}

void VoidShellApp::UpdateWidgetConfig(const ClockConfig& updated, bool sizeChanged) {
    ActiveWidgetEntry* e = FindWidget(updated.id);
    if (e == nullptr) {
        return;
    }

    e->SetConfig(updated, !sizeChanged);
    if (sizeChanged) {
        ApplyWidgetPlacement(e, { updated.gridCol, updated.gridRow }, true);
    }
    SaveConfig();
    if (picker_ && picker_->IsVisible() && manager_ && manager_->IsVisible()) manager_->Refresh();
}

void VoidShellApp::RemoveWidget(std::uint32_t id) {
    auto it = std::find_if(widgets_.begin(), widgets_.end(), [id](const auto& w) {
        return w.config().id == id;
    });
    if (it == widgets_.end()) {
        return;
    }

    it->StopAndDestroy();
    widgets_.erase(it);

    SaveConfig();
    UpdateTrayTooltip();
    if (manager_) {
        manager_->Refresh();
    }
}

void VoidShellApp::RemoveAllWidgets() {
    for (auto& w : widgets_) {
        w.StopAndDestroy();
    }
    widgets_.clear();

    SaveConfig();
    UpdateTrayTooltip();
    if (manager_) {
        manager_->Refresh();
    }
}

bool VoidShellApp::ApplyDesktop(const std::wstring& name, std::wstring& error) {
    std::vector<ClockConfig> design;
    if (!DesktopStore::Load(name, design, error)) {
        return false;
    }

    if (!desktopHost_.IsAlive()) {
        if (!desktopHost_.Locate()) {
            error = L"No se encontró SHELLDLL_DefView / SysListView32 en explorer.exe.";
            return false;
        }
        grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
        grid_.RefreshMetrics();
    }

    for (auto& widget : widgets_) {
        widget.StopAndDestroy();
    }
    widgets_.clear();

    bool allCreated = true;
    for (auto& config : design) {
        config.id = nextWidgetId_++;
        config.hasSavedPosition = true;
        if (!SpawnWidget(config, true)) {
            allCreated = false;
            break;
        }
    }

    SaveConfig();
    UpdateTrayTooltip();
    if (manager_) {
        manager_->Refresh();
    }
    if (!allCreated) {
        error = L"El diseño se aplicó parcialmente: no se pudieron crear todos los widgets.";
        return false;
    }
    return true;
}

void VoidShellApp::SnapWidget(std::uint32_t id, ClockSnapPreset preset) {
    ActiveWidgetEntry* e = FindWidget(id);
    if (e == nullptr) {
        return;
    }
    grid_.RefreshMetrics();
    const auto cell = ComputePresetCell(preset, e->config().gridCols, e->config().gridRows);
    ApplyWidgetPlacement(e, cell, true);
    SaveConfig();
    if (manager_ && manager_->IsVisible()) {
        manager_->Refresh();
    }
}

void VoidShellApp::ApplyWidgetPlacement(ActiveWidgetEntry* entry, CellCoord cell, bool resolveCollisions) {
    if (entry == nullptr || entry->base() == nullptr || !desktopHost_.IsAlive()) {
        return;
    }

    const auto clamped = grid_.ClampCellSpan(cell, entry->config().gridCols, entry->config().gridRows);
    entry->SetGridCell(clamped.col, clamped.row);

    const RECT lvRect = grid_.CellSpanToRect(clamped, entry->config().gridCols, entry->config().gridRows);
    const RECT parentRect = desktopHost_.ListViewToDefView(lvRect);

    entry->base()->SetBounds(
        parentRect.left,
        parentRect.top,
        parentRect.right - parentRect.left,
        parentRect.bottom - parentRect.top
    );

    if (resolveCollisions) {
        RunUnifiedCollisionPass();
    } else {
        UpdateAllWidgetStatuses();
    }
    entry->base()->Render();
}

void VoidShellApp::RunUnifiedCollisionPass() {
    if (inCollisionPass_ || widgets_.empty() || !desktopHost_.IsAlive()) {
        return;
    }

    inCollisionPass_ = true;
    const auto protectedRects = CollectProtectedRects();
    const auto report = grid_.ResolveCollisions(protectedRects);
    const bool autoArrange = grid_.IsAutoArrangeEnabled();
    const std::wstring hostClass = GetWindowClassText(desktopHost_.handles().hostParent);
    const int iconCount = report.totalIcons > 0 ? report.totalIcons : static_cast<int>(grid_.ReadIcons().size());

    for (auto& w : widgets_) {
        ClockStatusInfo info{};
        info.cellWidth = grid_.metrics().cellWidth;
        info.cellHeight = grid_.metrics().cellHeight;
        info.gridCol = w.config().gridCol;
        info.gridRow = w.config().gridRow;
        info.totalIcons = iconCount;
        info.autoArrangeEnabled = autoArrange;
        info.hostClass = hostClass;
        w.SetStatusInfo(std::move(info));
    }
    inCollisionPass_ = false;
}

void VoidShellApp::UpdateAllWidgetStatuses() {
    if (!desktopHost_.IsAlive()) {
        return;
    }
    const bool autoArrange = grid_.IsAutoArrangeEnabled();
    const std::wstring hostClass = GetWindowClassText(desktopHost_.handles().hostParent);
    const int iconCount = static_cast<int>(grid_.ReadIcons().size());

    for (auto& w : widgets_) {
        ClockStatusInfo info{};
        info.cellWidth = grid_.metrics().cellWidth;
        info.cellHeight = grid_.metrics().cellHeight;
        info.gridCol = w.config().gridCol;
        info.gridRow = w.config().gridRow;
        info.totalIcons = iconCount;
        info.autoArrangeEnabled = autoArrange;
        info.hostClass = hostClass;
        w.SetStatusInfo(std::move(info));
    }
}

void VoidShellApp::ReattachAfterExplorerRestart() {
    watcher_.Stop();
    trayIcon_.Restore();

    if (!desktopHost_.Locate()) {
        return;
    }

    grid_.Attach(desktopHost_.handles().listView, desktopHost_.handles().explorerPid);
    grid_.RefreshMetrics();

    for (auto& w : widgets_) {
        desktopHost_.AnchorWidget(w.hwnd());
        ApplyWidgetPlacement(&w, { w.config().gridCol, w.config().gridRow }, false);
    }

    if (!widgets_.empty()) {
        RunUnifiedCollisionPass();
    }

    watcher_.Start(
        desktopHost_.handles().explorerPid,
        desktopHost_.handles().listView,
        hostHwnd_,
        WM_DESKTOP_ICON_EVENT
    );
}

CellCoord VoidShellApp::PreferredCell(const ClockConfig& cfg) {
    if (pickerPending_) {
        pickerPending_ = false;
        POINT pt = pickerAnchor_;
        if (ScreenToClient(desktopHost_.handles().listView,&pt))
            return grid_.ClampCellSpan(grid_.PointToCell(pt),cfg.gridCols,cfg.gridRows);
    }
    return ComputePresetCell(ClockSnapPreset::TopRight,cfg.gridCols,cfg.gridRows);
}

void VoidShellApp::OpenPicker(POINT anchor, bool wallpapers) {
    pickerAnchor_ = anchor;
    pickerPending_ = !wallpapers;
    if (picker_ && (picker_->hwnd() || picker_->Create(hInstance_, true))) {
        picker_->ShowPicker(anchor, 0, wallpapers);
    } else {
        OpenManager();
    }
}

void VoidShellApp::OpenManager(std::uint32_t selectId) {
    pickerPending_ = false;
    if (selectId && picker_ && (picker_->hwnd() || picker_->Create(hInstance_,true))) {
        POINT cursor{};
        GetCursorPos(&cursor);
        picker_->ShowPicker(cursor,selectId);
        return;
    }
    if (picker_ && picker_->IsVisible()) picker_->Hide();
    if (manager_) {
        manager_->Show(selectId);
    }
}

void VoidShellApp::ShowTrayContextMenu() {
    HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    ::AppendMenuW(menu, MF_STRING, kTrayOpenManager, L"Abrir gestor de widgets");
    ::SetMenuDefaultItem(menu, kTrayOpenManager, FALSE);
    ::AppendMenuW(menu, MF_STRING, kTrayAddClock, L"Agregar reloj");
    ::AppendMenuW(menu, MF_STRING, kTrayAddMusic, L"Agregar reproductor de música");
    ::AppendMenuW(menu, MF_STRING, kTrayAddImage, L"Agregar imagen...");
    ::AppendMenuW(menu, MF_STRING, kTrayAddApp, L"Agregar App vacío");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING | (widgets_.empty() ? MF_GRAYED : 0), kTrayResolveCollisions, L"Reubicar iconos colisionando");
    ::AppendMenuW(menu, MF_STRING | (widgets_.empty() ? MF_GRAYED : 0), kTrayRemoveAll, L"Quitar todos los widgets");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kTrayExit, L"Salir de VoidShell");

    POINT cursor{};
    ::GetCursorPos(&cursor);
    ::SetForegroundWindow(hostHwnd_);
    const UINT cmd = ::TrackPopupMenu(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        cursor.x,
        cursor.y,
        0,
        hostHwnd_,
        nullptr
    );
    ::PostMessageW(hostHwnd_, WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    switch (cmd) {
    case kTrayOpenManager:
        OpenManager();
        break;
    case kTrayAddClock:
        AddNewWidget(WidgetKind::Clock, ClockStyle::Minimal, MusicStyle::ClassicDark);
        break;
    case kTrayAddMusic:
        AddNewWidget(WidgetKind::Music, ClockStyle::Minimal, MusicStyle::ClassicDark);
        break;
    case kTrayAddImage: {
        std::wstring path;
        if (ImageWidget::PickImagePath(nullptr, path)) {
            AddNewImageWidget(path);
        }
        break;
    }
    case kTrayAddApp:
        AddNewAppWidget(L"");
        break;
    case kTrayResolveCollisions:
        grid_.RefreshMetrics();
        RunUnifiedCollisionPass();
        break;
    case kTrayRemoveAll:
        RemoveAllWidgets();
        break;
    case kTrayExit:
        ::PostQuitMessage(0);
        break;
    default:
        break;
    }
}

LRESULT CALLBACK VoidShellApp::HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    VoidShellApp* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<VoidShellApp*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hostHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<VoidShellApp*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self != nullptr) {
        return self->HandleHostMessage(msg, wParam, lParam);
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT VoidShellApp::HandleHostMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        ReattachAfterExplorerRestart();
        return 0;
    }

    switch (msg) {
    case shellnew::openWallpapers:
        OpenPicker({static_cast<LONG>(wParam),static_cast<LONG>(lParam)}, true);
        return 1;
    case shellnew::openPicker:
        OpenPicker({static_cast<LONG>(wParam),static_cast<LONG>(lParam)});
        return 1;
    case WM_TRAY_ICON:
        switch (LOWORD(lParam)) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            OpenManager();
            break;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowTrayContextMenu();
            break;
        default:
            break;
        }
        return 0;

    case WM_DESKTOP_ICON_EVENT: {
        bool anyDragging = false;
        for (const auto& w : widgets_) {
            if (w.isDragging()) {
                anyDragging = true;
                break;
            }
        }
        if (!inCollisionPass_ && !anyDragging && !widgets_.empty()) {
            ::SetTimer(hostHwnd_, kCollisionTimerId, kCollisionDebounceMs, nullptr);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == kCollisionTimerId) {
            ::KillTimer(hostHwnd_, kCollisionTimerId);
            bool anyDragging = false;
            for (const auto& w : widgets_) {
                if (w.isDragging()) {
                    anyDragging = true;
                    break;
                }
            }
            if (!anyDragging) {
                RunUnifiedCollisionPass();
            }
        }
        return 0;

    case WM_REMOVE_WIDGET_ASYNC:
        RemoveWidget(static_cast<std::uint32_t>(wParam));
        return 0;

    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        if (desktopHost_.IsAlive()) {
            grid_.RefreshMetrics();
            for (auto& w : widgets_) {
                ApplyWidgetPlacement(&w, { w.config().gridCol, w.config().gridRow }, false);
            }
            if (!widgets_.empty()) {
                RunUnifiedCollisionPass();
            }
        }
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(hostHwnd_, msg, wParam, lParam);
}

} // namespace voidshell
