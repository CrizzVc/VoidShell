#pragma once

#include <windows.h>
#include <cstdint>

namespace voidshell {

bool ShowColorPickerDialog(HWND owner, std::uint32_t& rgb);

} // namespace voidshell
