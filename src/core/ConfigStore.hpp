#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "widgets/ClockConfig.hpp"

namespace voidshell {

class ConfigStore {
public:
    static std::wstring GetConfigFilePath();

    // Returns true if a config file existed and was loaded (even if it contains 0 widgets).
    static bool Load(std::vector<ClockConfig>& outWidgets, std::uint32_t& outNextId);
    static bool Save(const std::vector<ClockConfig>& widgets, std::uint32_t nextId);
};

} // namespace voidshell
