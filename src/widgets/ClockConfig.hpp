#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <array>
#include <cwchar>
#include <cmath>

namespace voidshell {

inline float RelativeLuminance(std::uint32_t rgb) noexcept {
    auto linear=[](unsigned component) {
        float v=(component&255)/255.f;
        return v<=.04045f ? v/12.92f : std::pow((v+.055f)/1.055f,2.4f);
    };
    return .2126f*linear(rgb>>16)+.7152f*linear(rgb>>8)+.0722f*linear(rgb);
}

inline bool UseDarkText(std::uint32_t background) noexcept {
    return RelativeLuminance(background)>.179f;
}

inline std::uint32_t ReadableText(std::uint32_t preferred, std::uint32_t background) noexcept {
    float a=RelativeLuminance(preferred)+.05f, b=RelativeLuminance(background)+.05f;
    if (a>=4.5f*b || b>=4.5f*a) return preferred;
    return UseDarkText(background) ? 0x08090Bu : 0xFFFFFFu;
}

enum class WidgetKind : int {
    Clock = 0,
    Music = 1,
    Image = 2,
    Calendar = 3,
    App = 4
};

enum class ImageFit : int {
    Cover = 0,   // Recorta para llenar la tarjeta sin deformar
    Contain = 1, // Muestra la imagen completa con márgenes
    Stretch = 2  // Estira al tamaño de la tarjeta
};

inline constexpr int kImageMinCells = 2;
inline constexpr int kImageMaxCells = 4;   // Filas máximas
inline constexpr int kImageMaxCols = 10;   // Columnas máximas

enum class Indicator : int { Empty, Ram, Gpu, Internet, Bluetooth, Cpu, Battery1, Battery2, Battery3, Battery4, Count };
inline constexpr const wchar_t* kIndicatorNames[] = {
    L"Ocultar", L"RAM", L"GPU", L"Internet", L"Bluetooth", L"CPU",
    L"Batería 1", L"Batería 2", L"Batería 3", L"Batería 4"
};
using Indicators = std::array<Indicator,4>;
inline constexpr Indicators kSystemIndicators{Indicator::Ram, Indicator::Gpu, Indicator::Internet, Indicator::Bluetooth};

enum class ClockStyle : int {
    Minimal = 0,
    Analog = 1,
    Split = 2,
    Neon = 3,
    SplitXL = 4, Dial, Batteries, Weather, Volume
};

enum class MusicStyle : int {
    ClassicDark = 0,
    SplitLight = 1,
    PanoramicDark = 2, Solid
};

inline constexpr const wchar_t* WidgetKindId(WidgetKind kind) noexcept {
    switch (kind) {
    case WidgetKind::Music: return L"music";
    case WidgetKind::Image: return L"image";
    case WidgetKind::Calendar: return L"calendar";
    case WidgetKind::App: return L"app";
    case WidgetKind::Clock:
    default:                return L"clock";
    }
}

inline WidgetKind ParseWidgetKind(const std::wstring& value) noexcept {
    if (value == L"music") return WidgetKind::Music;
    if (value == L"image") return WidgetKind::Image;
    if (value == L"calendar") return WidgetKind::Calendar;
    if (value == L"app") return WidgetKind::App;
    return WidgetKind::Clock;
}

struct AccentColor {
    const wchar_t* name;
    std::uint32_t rgb; // 0xRRGGBB
};

inline constexpr AccentColor kAccentPalette[] = {
    { L"Azul",      0x60A5FA },
    { L"Violeta",   0xA78BFA },
    { L"Esmeralda", 0x34D399 },
    { L"Ámbar",     0xFBBF24 },
    { L"Coral",     0xFB7185 },
    { L"Hielo",     0xE2E8F0 }
};

inline constexpr int kAccentPaletteCount = static_cast<int>(sizeof(kAccentPalette) / sizeof(kAccentPalette[0]));

inline constexpr const wchar_t* ClockStyleName(ClockStyle style) noexcept {
    switch (style) {
    case ClockStyle::Dial: return L"Esfera";
    case ClockStyle::Batteries: return L"Sistema";
    case ClockStyle::Volume: return L"Volumen";
    case ClockStyle::Weather: return L"Clima";
    case ClockStyle::Minimal: return L"Minimal";
    case ClockStyle::Analog:  return L"Analógico";
    case ClockStyle::Split:   return L"Split";
    case ClockStyle::Neon:    return L"Anillo";
    case ClockStyle::SplitXL: return L"Split XL";
    default:                  return L"Minimal";
    }
}

inline constexpr const wchar_t* ClockStyleId(ClockStyle style) noexcept {
    switch (style) {
    case ClockStyle::Dial: return L"Dial";
    case ClockStyle::Batteries: return L"Batteries";
    case ClockStyle::Volume: return L"Volume";
    case ClockStyle::Weather: return L"Weather";
    case ClockStyle::Minimal: return L"minimal";
    case ClockStyle::Analog:  return L"analog";
    case ClockStyle::Split:   return L"split";
    case ClockStyle::Neon:    return L"neon";
    case ClockStyle::SplitXL: return L"split_xl";
    default:                  return L"minimal";
    }
}

inline ClockStyle ParseClockStyle(const std::wstring& value) noexcept {
    if (value == L"Dial") return ClockStyle::Dial;
    if (value == L"Batteries") return ClockStyle::Batteries;
    if (value == L"Volume") return ClockStyle::Volume;
    if (value == L"Weather") return ClockStyle::Weather;
    if (value == L"analog") return ClockStyle::Analog;
    if (value == L"split")  return ClockStyle::Split;
    if (value == L"neon")   return ClockStyle::Neon;
    if (value == L"split_xl") return ClockStyle::SplitXL;
    return ClockStyle::Minimal;
}

inline constexpr const wchar_t* MusicStyleName(MusicStyle style) noexcept {
    if (style == MusicStyle::Solid) return L"Color de portada";
    if (style == MusicStyle::SplitLight) return L"Split Claro";
    if (style == MusicStyle::PanoramicDark) return L"Panorámico";
    return L"Clásico";
}

inline constexpr const wchar_t* MusicStyleId(MusicStyle style) noexcept {
    if (style == MusicStyle::Solid) return L"solid";
    if (style == MusicStyle::SplitLight) return L"split_light";
    if (style == MusicStyle::PanoramicDark) return L"panoramic_dark";
    return L"classic_dark";
}

inline MusicStyle ParseMusicStyle(const std::wstring& value) noexcept {
    if (value == L"solid") return MusicStyle::Solid;
    if (value == L"split_light") return MusicStyle::SplitLight;
    if (value == L"panoramic_dark") return MusicStyle::PanoramicDark;
    return MusicStyle::ClassicDark;
}

inline constexpr const wchar_t* ImageFitName(ImageFit fit) noexcept {
    switch (fit) {
    case ImageFit::Contain: return L"Contener";
    case ImageFit::Stretch: return L"Estirar";
    case ImageFit::Cover:
    default:                return L"Cubrir";
    }
}

inline constexpr const wchar_t* ImageFitId(ImageFit fit) noexcept {
    switch (fit) {
    case ImageFit::Contain: return L"contain";
    case ImageFit::Stretch: return L"stretch";
    case ImageFit::Cover:
    default:                return L"cover";
    }
}

inline ImageFit ParseImageFit(const std::wstring& value) noexcept {
    if (value == L"contain") return ImageFit::Contain;
    if (value == L"stretch") return ImageFit::Stretch;
    return ImageFit::Cover;
}

struct ClockConfig {
    std::uint32_t id = 1;
    WidgetKind kind = WidgetKind::Clock;
    std::wstring name = L"Reloj";
    ClockStyle style = ClockStyle::Minimal;
    MusicStyle musicStyle = MusicStyle::ClassicDark;
    std::uint32_t accentRgb = 0x60A5FA;
    std::uint32_t backgroundRgb = 0x263967;
    std::uint32_t calendarFontRgb = 0xF5F7FF; // 0xRRGGBB
    std::uint32_t clockBackgroundRgb = 0x263967;
    std::uint32_t clockBorderRgb = 0x60A5FA;
    int clockBorderWidth = 2;
    int clockFontSize = 0;
    std::wstring customFontFamily;
    Indicators indicators = kSystemIndicators;
    std::wstring city; // Empty selects automatic location.
    float opacity = 0.72f; // Background card opacity [0.25 .. 0.96]
    int gridCol = 0;
    int gridRow = 0;
    int gridCols = 2;
    int gridRows = 2;
    bool use24Hour = true;
    bool showSeconds = true;
    bool showDate = true;
    bool showBorder = true;
    bool showBackground = true;
    bool blurArtBackground = false;
    bool hasSavedPosition = false;
    std::wstring imagePath;
    ImageFit imageFit = ImageFit::Cover;
    std::wstring appTargetPath;
    std::wstring appArguments;
    std::wstring appWorkingDirectory;
    std::uint32_t appBackgroundRgb = 0x263967;
    std::wstring appIconPath;
    std::wstring appIconImagePath;
    ImageFit appIconFit = ImageFit::Contain;
    bool appIconInset = false;
    int appIconIndex = 0;
};

inline ClockConfig NewPanelConfig(std::uint32_t id, WidgetKind kind, ClockStyle initialStyle, MusicStyle initialMusicStyle) {
    ClockConfig cfg{};
    cfg.id = id;
    cfg.kind = kind;
    wchar_t nameBuf[64]{};
    if (kind == WidgetKind::Music) {
        std::swprintf(nameBuf, 64, L"Música %u", cfg.id);
        cfg.musicStyle = initialMusicStyle;
        cfg.opacity = 0.92f;
        cfg.gridCols = 4;
        cfg.gridRows = 2;
    } else if (kind == WidgetKind::Calendar) {
        std::swprintf(nameBuf, 64, L"Calendario %u", cfg.id);
        cfg.backgroundRgb = 0x263967;
        cfg.opacity = 0.90f;
        cfg.gridCols = 5;
        cfg.gridRows = 4;
    } else {
        std::swprintf(nameBuf, 64, L"Reloj %u", cfg.id);
        cfg.style = initialStyle;
        cfg.accentRgb = kAccentPalette[static_cast<int>(initialStyle) % kAccentPaletteCount].rgb;
        cfg.opacity = 0.72f;
        if (initialStyle >= ClockStyle::Dial) {
            std::swprintf(nameBuf, 64, L"%s %u", ClockStyleName(initialStyle), cfg.id);
            cfg.accentRgb = 0x383838;
            cfg.opacity = 0.96f;
            cfg.showBorder = false;
            cfg.gridCols = initialStyle == ClockStyle::Dial ? 2 : 4;
            if (initialStyle == ClockStyle::Batteries) {
                cfg.gridCols = 3;
                cfg.indicators = kSystemIndicators;
            }
            cfg.gridRows = 2;
            if (initialStyle == ClockStyle::Volume) {
                cfg.gridCols = 1;
                cfg.accentRgb = 0x202023;
            }
        } else if (initialStyle == ClockStyle::SplitXL) {
            cfg.gridCols = 3;
            cfg.gridRows = 1;
            cfg.showSeconds = false;
        } else {
            cfg.gridCols = 2;
            cfg.gridRows = 2;
        }
    }
    cfg.name = nameBuf;
    return cfg;
}

} // namespace voidshell
