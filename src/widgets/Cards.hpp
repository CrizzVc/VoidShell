#pragma once
#include "widgets/ClockConfig.hpp"
#include "core/MediaMonitor.hpp"
#include <d2d1.h>
#include <dwrite.h>

namespace voidshell {
void DrawPanel(ID2D1RenderTarget*, IDWriteFactory*, D2D1_RECT_F, const ClockConfig&, HWND);

bool EditCity(HWND, std::wstring&);
}
