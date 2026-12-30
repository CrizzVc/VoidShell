#pragma once
#include "widgets/ClockConfig.hpp"
#include "core/MediaMonitor.hpp"
#include <d2d1.h>
#include <dwrite.h>

namespace voidshell {
void DrawPanel(ID2D1RenderTarget*, IDWriteFactory*, D2D1_RECT_F, const ClockConfig&, HWND);

enum class VolumeAction { Read, Set, Step, Mute };
struct VolumeState { float level; bool muted; };
VolumeState SystemVolume(VolumeAction action = VolumeAction::Read, float value = 0);
bool EditCity(HWND, std::wstring&);
}
