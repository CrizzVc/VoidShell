#pragma once

#include <windows.h>
#include <cstdint>
#include <string>

namespace voidshell {

enum class ClockStyle : int {
    Minimal = 0,
    Analog = 1,
    Split = 2,
    Neon = 3
};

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
    case ClockStyle::Minimal: return L"Minimal";
    case ClockStyle::Analog:  return L"Analógico";
    case ClockStyle::Split:   return L"Split";
    case ClockStyle::Neon:    return L"Anillo";
    default:                  return L"Minimal";
    }
}

inline constexpr const wchar_t* ClockStyleId(ClockStyle style) noexcept {
    switch (style) {
    case ClockStyle::Minimal: return L"minimal";
    case ClockStyle::Analog:  return L"analog";
    case ClockStyle::Split:   return L"split";
    case ClockStyle::Neon:    return L"neon";
    default:                  return L"minimal";
    }
}

inline ClockStyle ParseClockStyle(const std::wstring& value) noexcept {
    if (value == L"analog") return ClockStyle::Analog;
    if (value == L"split")  return ClockStyle::Split;
    if (value == L"neon")   return ClockStyle::Neon;
    return ClockStyle::Minimal;
}

struct ClockConfig {
    std::uint32_t id = 1;
    std::wstring name = L"Reloj";
    ClockStyle style = ClockStyle::Minimal;
    std::uint32_t accentRgb = 0x60A5FA;
    float opacity = 0.72f; // Background card opacity [0.25 .. 0.96]
    int gridCol = 0;
    int gridRow = 0;
    int gridCols = 2;
    int gridRows = 2;
    bool use24Hour = true;
    bool showSeconds = true;
    bool showDate = true;
    bool hasSavedPosition = false;
};

} // namespace voidshell
