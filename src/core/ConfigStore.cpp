#include "core/ConfigStore.hpp"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace voidshell {

namespace {

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) {
        return {};
    }
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int size = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

std::string Trim(std::string s) {
    auto isSpace = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

} // namespace

std::wstring ConfigStore::GetConfigFilePath() {
    PWSTR appData = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData != nullptr) {
        dir = std::filesystem::path(appData) / L"VoidShell";
        ::CoTaskMemFree(appData);
    } else {
        dir = std::filesystem::current_path();
    }
    return (dir / L"widgets.ini").wstring();
}

bool ConfigStore::Load(std::vector<ClockConfig>& outWidgets, std::uint32_t& outNextId, bool* fixedSpacing) {
    return LoadFromFile(GetConfigFilePath(), outWidgets, outNextId, fixedSpacing);
}

bool ConfigStore::LoadFromFile(const std::wstring& path, std::vector<ClockConfig>& outWidgets, std::uint32_t& outNextId, bool* fixedSpacing) {
    if (fixedSpacing) *fixedSpacing = false;
    outWidgets.clear();
    outNextId = 1;

    const std::filesystem::path filePath(path);
    if (!std::filesystem::exists(filePath)) {
        return false;
    }

    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    std::string line;
    bool inWidget = false;
    ClockConfig current{};
    std::uint32_t maxSeenId = 0;

    auto flushCurrent = [&]() {
        if (inWidget) {
            current.opacity = std::clamp(current.opacity, 0.25f, 0.96f);
            current.clockBorderWidth = std::clamp(current.clockBorderWidth, 1, 10);
            current.clockFontSize = std::clamp(current.clockFontSize, 0, 200);
            if (current.kind == WidgetKind::App) {
                current.gridCols = 1;
                current.gridRows = 1;
                current.showBorder = false;
            } else if (current.kind == WidgetKind::Clock && current.style == ClockStyle::Volume) {
                if (current.gridCols == 1) current.gridRows = std::clamp(current.gridRows,2,3);
                else {
                    current.gridCols = std::clamp(current.gridCols,2,3);
                    current.gridRows = 1;
                }
            } else if (current.kind == WidgetKind::Clock && current.style == ClockStyle::Batteries) {
                current.gridCols = std::clamp(current.gridCols, 3, 4);
                current.gridRows = 2;
            } else if (current.kind == WidgetKind::Image) {
                current.gridCols = std::clamp(current.gridCols, kImageMinCells, kImageMaxCols);
                current.gridRows = std::clamp(current.gridRows, kImageMinCells, kImageMaxCells);
            } else {
                current.gridCols = std::clamp(current.gridCols, 1, 6);
                current.gridRows = std::clamp(current.gridRows, 1, 6);
            }
            if (current.id == 0) {
                current.id = ++maxSeenId;
            } else {
                maxSeenId = std::max(maxSeenId, current.id);
            }
            outWidgets.push_back(current);
            inWidget = false;
        }
    };

    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }

        if (line.front() == '[' && line.back() == ']') {
            flushCurrent();
            const std::string section = line.substr(1, line.size() - 2);
            if (section == "widget") {
                current = ClockConfig{};
                current.hasSavedPosition = true;
                inWidget = true;
            }
            continue;
        }

        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }

        const std::string key = Trim(line.substr(0, eq));
        const std::string val = Trim(line.substr(eq + 1));

        if (!inWidget) {
            if (key == "widget_spacing" && fixedSpacing) *fixedSpacing = val == "76x98";
            if (key == "next_id") {
                try {
                    outNextId = static_cast<std::uint32_t>(std::stoul(val));
                } catch (...) {}
            }
            continue;
        }

        try {
            if (key == "id") {
                current.id = static_cast<std::uint32_t>(std::stoul(val));
            } else if (key == "kind") {
                current.kind = ParseWidgetKind(Utf8ToWide(val));
            } else if (key == "name") {
                current.name = Utf8ToWide(val);
            } else if (key == "style") {
                current.style = ParseClockStyle(Utf8ToWide(val));
                if (current.style == ClockStyle::Batteries)
                    current.indicators = {Indicator::Battery1, Indicator::Battery2, Indicator::Battery3, Indicator::Battery4};
            } else if (key == "music_style") {
                current.musicStyle = ParseMusicStyle(Utf8ToWide(val));
            } else if (key == "indicators") {
                std::istringstream values(val);
                Indicators slots{};
                bool valid = true, any = false;
                for (auto& slot : slots) {
                    int id;
                    if (!(values >> id) || id < 0 || id >= static_cast<int>(Indicator::Count)) {
                        valid = false;
                        break;
                    }
                    slot = static_cast<Indicator>(id);
                    any |= id != 0;
                }
                if (valid && any) current.indicators = slots;
            } else if (key == "city") {
                current.city = val == "Bursa" ? L"" : Utf8ToWide(val);
            } else if (key == "weather_city") {
                current.city = Utf8ToWide(val);
            } else if (key == "blur_bg") {
                current.blurArtBackground = (val == "1" || val == "true");
            } else if (key == "accent") {
                current.accentRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "background") {
                current.backgroundRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "calendar_font") {
                current.calendarFontRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "clock_background") {
                current.clockBackgroundRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "clock_border") {
                current.clockBorderRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "clock_border_width") {
                current.clockBorderWidth = std::stoi(val);
            } else if (key == "clock_font_size") {
                current.clockFontSize = std::stoi(val);
            } else if (key == "clock_font") {
                current.customFontFamily = Utf8ToWide(val);
            } else if (key == "opacity") {
                current.opacity = std::stof(val);
            } else if (key == "col") {
                current.gridCol = std::stoi(val);
            } else if (key == "row") {
                current.gridRow = std::stoi(val);
            } else if (key == "cols") {
                current.gridCols = std::stoi(val);
            } else if (key == "rows") {
                current.gridRows = std::stoi(val);
            } else if (key == "use_24h") {
                current.use24Hour = (val == "1" || val == "true");
            } else if (key == "show_seconds") {
                current.showSeconds = (val == "1" || val == "true");
            } else if (key == "show_date") {
                current.showDate = (val == "1" || val == "true");
            } else if (key == "show_border") {
                current.showBorder = (val == "1" || val == "true");
            } else if (key == "show_background") {
                current.showBackground = (val == "1" || val == "true");
            } else if (key == "image_path") {
                current.imagePath = Utf8ToWide(val);
            } else if (key == "image_fit") {
                current.imageFit = ParseImageFit(Utf8ToWide(val));
            } else if (key == "app_target") {
                current.appTargetPath = Utf8ToWide(val);
            } else if (key == "app_arguments") {
                current.appArguments = Utf8ToWide(val);
            } else if (key == "app_working_directory") {
                current.appWorkingDirectory = Utf8ToWide(val);
            } else if (key == "app_background") {
                current.appBackgroundRgb = static_cast<std::uint32_t>(std::stoul(val, nullptr, 16)) & 0xFFFFFFu;
            } else if (key == "app_icon_path") {
                current.appIconPath = Utf8ToWide(val);
            } else if (key == "app_icon_image") {
                current.appIconImagePath = Utf8ToWide(val);
            } else if (key == "app_icon_fit") {
                current.appIconFit = ParseImageFit(Utf8ToWide(val));
            } else if (key == "app_icon_inset") {
                current.appIconInset = (val == "1" || val == "true");
            } else if (key == "app_icon_index") {
                current.appIconIndex = std::stoi(val);
            }
        } catch (...) {
            // Keep default value for malformed fields.
        }
    }

    flushCurrent();
    if (outNextId <= maxSeenId) {
        outNextId = maxSeenId + 1;
    }

    return true;
}

bool ConfigStore::Save(const std::vector<ClockConfig>& widgets, std::uint32_t nextId, bool fixedSpacing) {
    return SaveToFile(GetConfigFilePath(), widgets, nextId, fixedSpacing);
}

bool ConfigStore::SaveToFile(const std::wstring& path, const std::vector<ClockConfig>& widgets, std::uint32_t nextId, bool fixedSpacing) {
    const std::filesystem::path filePath(path);
    std::error_code ec;
    std::filesystem::create_directories(filePath.parent_path(), ec);

    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out << "[app]\n";
    if (fixedSpacing) out << "widget_spacing=76x98\n";
    out << "next_id=" << nextId << "\n\n";

    for (const auto& w : widgets) {
        wchar_t accentBuf[16]{};
        std::swprintf(accentBuf, sizeof(accentBuf) / sizeof(wchar_t), L"%06X", w.accentRgb & 0xFFFFFFu);

        out << "[widget]\n";
        out << "id=" << w.id << "\n";
        out << "kind=" << WideToUtf8(WidgetKindId(w.kind)) << "\n";
        out << "name=" << WideToUtf8(w.name) << "\n";
        out << "style=" << WideToUtf8(ClockStyleId(w.style)) << "\n";
        out << "music_style=" << WideToUtf8(MusicStyleId(w.musicStyle)) << "\n";
        if (w.kind == WidgetKind::Clock) {
            out << "indicators=";
            for (auto slot : w.indicators) out << static_cast<int>(slot) << ' ';
            out << "\n";
        }
        out << "weather_city=" << WideToUtf8(w.city) << "\n";
        out << "blur_bg=" << (w.blurArtBackground ? 1 : 0) << "\n";
        out << "accent=" << WideToUtf8(accentBuf) << "\n";
        if (w.kind == WidgetKind::Clock) {
            wchar_t clockBackgroundBuf[16]{};
            wchar_t clockBorderBuf[16]{};
            std::swprintf(clockBackgroundBuf, sizeof(clockBackgroundBuf) / sizeof(wchar_t), L"%06X", w.clockBackgroundRgb & 0xFFFFFFu);
            std::swprintf(clockBorderBuf, sizeof(clockBorderBuf) / sizeof(wchar_t), L"%06X", w.clockBorderRgb & 0xFFFFFFu);
            out << "clock_background=" << WideToUtf8(clockBackgroundBuf) << "\n";
            out << "clock_border=" << WideToUtf8(clockBorderBuf) << "\n";
            out << "clock_border_width=" << std::clamp(w.clockBorderWidth, 1, 10) << "\n";
            out << "clock_font_size=" << std::clamp(w.clockFontSize, 0, 200) << "\n";
            out << "clock_font=" << WideToUtf8(w.customFontFamily) << "\n";
        }
        if (w.kind == WidgetKind::Calendar) {
            wchar_t backgroundBuf[16]{};
            wchar_t fontBuf[16]{};
            std::swprintf(backgroundBuf, sizeof(backgroundBuf) / sizeof(wchar_t), L"%06X", w.backgroundRgb & 0xFFFFFFu);
            std::swprintf(fontBuf, sizeof(fontBuf) / sizeof(wchar_t), L"%06X", w.calendarFontRgb & 0xFFFFFFu);
            out << "background=" << WideToUtf8(backgroundBuf) << "\n";
            out << "calendar_font=" << WideToUtf8(fontBuf) << "\n";
        }
        out << "opacity=" << w.opacity << "\n";
        out << "col=" << w.gridCol << "\n";
        out << "row=" << w.gridRow << "\n";
        out << "cols=" << w.gridCols << "\n";
        out << "rows=" << w.gridRows << "\n";
        out << "use_24h=" << (w.use24Hour ? 1 : 0) << "\n";
        out << "show_seconds=" << (w.showSeconds ? 1 : 0) << "\n";
        out << "show_date=" << (w.showDate ? 1 : 0) << "\n";
        out << "show_border=" << (w.showBorder ? 1 : 0) << "\n";
        out << "show_background=" << (w.showBackground ? 1 : 0) << "\n";
        if (w.kind == WidgetKind::Image) {
            out << "image_path=" << WideToUtf8(w.imagePath) << "\n";
            out << "image_fit=" << WideToUtf8(ImageFitId(w.imageFit)) << "\n";
        }
        if (w.kind == WidgetKind::App) {
            out << "app_target=" << WideToUtf8(w.appTargetPath) << "\n";
            out << "app_arguments=" << WideToUtf8(w.appArguments) << "\n";
            out << "app_working_directory=" << WideToUtf8(w.appWorkingDirectory) << "\n";
            wchar_t appBackgroundBuf[16]{};
            std::swprintf(appBackgroundBuf, sizeof(appBackgroundBuf) / sizeof(wchar_t), L"%06X", w.appBackgroundRgb & 0xFFFFFFu);
            out << "app_background=" << WideToUtf8(appBackgroundBuf) << "\n";
            out << "app_icon_path=" << WideToUtf8(w.appIconPath) << "\n";
            out << "app_icon_image=" << WideToUtf8(w.appIconImagePath) << "\n";
            out << "app_icon_fit=" << WideToUtf8(ImageFitId(w.appIconFit)) << "\n";
            out << "app_icon_inset=" << (w.appIconInset ? 1 : 0) << "\n";
            out << "app_icon_index=" << w.appIconIndex << "\n";
        }
        out << "\n";
    }

    return out.good();
}

} // namespace voidshell
