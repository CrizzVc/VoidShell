#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "widgets/ClockConfig.hpp"

namespace voidshell {

struct DesktopDesign {
    std::wstring name;
    std::size_t widgetCount = 0;
};

class DesktopStore {
public:
    static std::vector<DesktopDesign> List();
    static bool Save(const std::wstring& name, const std::vector<ClockConfig>& widgets, std::wstring& error);
    static bool Load(const std::wstring& name, std::vector<ClockConfig>& widgets, std::wstring& error);
    static bool Delete(const std::wstring& name, std::wstring& error);
    static bool Export(const std::wstring& name, const std::wstring& archivePath, std::wstring& error);
    static bool Import(const std::wstring& archivePath, std::wstring& error);
};

} // namespace voidshell
