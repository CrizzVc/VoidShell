#include "core/DesktopStore.hpp"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <filesystem>
#include <string>

#include "core/ConfigStore.hpp"

namespace voidshell {

namespace {

std::filesystem::path GetDesktopDirectory() {
    return std::filesystem::path(ConfigStore::GetConfigFilePath()).parent_path() / L"desktops";
}

bool IsSafeName(const std::wstring& name) {
    if (name.empty() || name == L"." || name == L"..") {
        return false;
    }
    return name.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos &&
        name.back() != L'.' && name.back() != L' ';
}

std::filesystem::path GetDesignPath(const std::wstring& name) {
    return GetDesktopDirectory() / (name + L".ini");
}

std::filesystem::path GetAssetsPath(const std::wstring& name) {
    return GetDesktopDirectory() / (name + L"_assets");
}

std::wstring FindRarExecutable(bool forCreation) {
    const wchar_t* names[] = { L"Rar.exe", L"WinRAR.exe", L"UnRAR.exe" };
    for (const wchar_t* name : names) {
        wchar_t found[MAX_PATH]{};
        if (::SearchPathW(nullptr, name, nullptr, MAX_PATH, found, nullptr) > 0) {
            if (forCreation && std::wstring(name) == L"UnRAR.exe") {
                continue;
            }
            return found;
        }
    }

    wchar_t programFiles[MAX_PATH]{};
    const DWORD length = ::GetEnvironmentVariableW(L"ProgramFiles", programFiles, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        const std::filesystem::path candidate = std::filesystem::path(programFiles) / L"WinRAR" / L"Rar.exe";
        if (std::filesystem::exists(candidate)) {
            return candidate.wstring();
        }
    }
    return {};
}

std::wstring QuoteArgument(const std::wstring& arg) {
    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(ch);
            backslashes = 0;
        } else {
            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(ch);
        }
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

bool RunRar(const std::wstring& executable, const std::wstring& arguments, std::wstring& error) {
    std::wstring commandLine = QuoteArgument(executable) + L" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!::CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        error = L"No se pudo iniciar WinRAR/RAR para procesar el archivo.";
        return false;
    }
    ::CloseHandle(process.hThread);
    ::WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exitCode = 1;
    const BOOL gotExitCode = ::GetExitCodeProcess(process.hProcess, &exitCode);
    ::CloseHandle(process.hProcess);
    if (!gotExitCode || exitCode != 0) {
        error = L"WinRAR/RAR no pudo completar la operación. Verifica el archivo y vuelve a intentarlo.";
        return false;
    }
    return true;
}

std::filesystem::path MakeTempDirectory(const wchar_t* prefix) {
    static unsigned long sequence = 0;
    const std::filesystem::path root = std::filesystem::temp_directory_path();
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::wstring leaf = std::wstring(prefix) + std::to_wstring(::GetCurrentProcessId()) +
            L"_" + std::to_wstring(++sequence);
        const std::filesystem::path path = root / leaf;
        std::error_code ec;
        if (std::filesystem::create_directory(path, ec)) {
            return path;
        }
    }
    return {};
}

class TempDirectory {
public:
    explicit TempDirectory(const wchar_t* prefix) : path_(MakeTempDirectory(prefix)) {}
    ~TempDirectory() {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path_, ec);
        }
    }
    const std::filesystem::path& path() const noexcept { return path_; }
private:
    std::filesystem::path path_;
};

bool CopyImageAssets(std::vector<ClockConfig>& widgets, const std::filesystem::path& assetsDir, std::wstring& error) {
    std::error_code ec;
    std::filesystem::create_directories(assetsDir, ec);
    if (ec) {
        error = L"No se pudo crear la carpeta de imágenes del diseño.";
        return false;
    }

    auto copy = [&](std::wstring& imagePath, std::size_t index, const wchar_t* prefix) {
        if (imagePath.empty()) {
            return true;
        }
        const std::filesystem::path source(imagePath);
        if (!std::filesystem::is_regular_file(source, ec) || ec) {
            error = L"No se encontró una imagen usada por el diseño: " + imagePath;
            return false;
        }
        const std::wstring filename = std::wstring(prefix) + std::to_wstring(index) + L"_" + source.filename().wstring();
        const std::filesystem::path destination = assetsDir / filename;
        std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = L"No se pudo copiar la imagen: " + imagePath;
            return false;
        }
        imagePath = destination.wstring();
        return true;
    };

    for (std::size_t i = 0; i < widgets.size(); ++i) {
        if (!copy(widgets[i].imagePath, i, L"widget_") ||
            !copy(widgets[i].appIconImagePath, i, L"appicon_")) {
            return false;
        }
    }
    return true;
}

bool ResolvePackageImages(std::vector<ClockConfig>& widgets, const std::filesystem::path& root, std::wstring& error) {
    auto resolve = [&](std::wstring& imagePath) {
        if (imagePath.empty()) {
            return true;
        }
        const std::filesystem::path relative(imagePath);
        if (relative.is_absolute()) {
            error = L"El archivo de diseño contiene una ruta de imagen no válida.";
            return false;
        }
        for (const auto& part : relative) {
            if (part == L"..") {
                error = L"El archivo de diseño contiene una ruta de imagen no válida.";
                return false;
            }
        }
        const std::filesystem::path resolved = root / relative;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(resolved, ec) || ec) {
            error = L"No se encontró una imagen incluida en el archivo: " + imagePath;
            return false;
        }
        imagePath = resolved.wstring();
        return true;
    };
    for (auto& widget : widgets) {
        if (!resolve(widget.imagePath) || !resolve(widget.appIconImagePath)) {
            return false;
        }
    }
    return true;
}

} // namespace

std::vector<DesktopDesign> DesktopStore::List() {
    std::vector<DesktopDesign> designs;
    std::error_code ec;
    const auto directory = GetDesktopDirectory();
    if (!std::filesystem::exists(directory, ec)) {
        return designs;
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file() || entry.path().extension() != L".ini") {
            continue;
        }
        const std::wstring name = entry.path().stem().wstring();
        std::vector<ClockConfig> widgets;
        std::uint32_t nextId = 1;
        if (ConfigStore::LoadFromFile(entry.path().wstring(), widgets, nextId)) {
            designs.push_back({ name, widgets.size() });
        }
    }
    std::sort(designs.begin(), designs.end(), [](const auto& a, const auto& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return designs;
}

bool DesktopStore::Save(const std::wstring& name, const std::vector<ClockConfig>& widgets, std::wstring& error) {
    if (!IsSafeName(name)) {
        error = L"El nombre del diseño no es válido.";
        return false;
    }
    const auto filePath = GetDesignPath(name);
    std::error_code ec;
    if (std::filesystem::exists(filePath, ec)) {
        error = L"Ya existe un diseño con ese nombre.";
        return false;
    }
    std::filesystem::create_directories(GetDesktopDirectory(), ec);
    if (ec) {
        error = L"No se pudo crear la carpeta de diseños.";
        return false;
    }
    auto storedWidgets = widgets;
    const auto assetsPath = GetAssetsPath(name);
    if (!CopyImageAssets(storedWidgets, assetsPath, error)) {
        std::filesystem::remove_all(assetsPath, ec);
        return false;
    }
    const std::uint32_t nextId = static_cast<std::uint32_t>(storedWidgets.size() + 1);
    if (!ConfigStore::SaveToFile(filePath.wstring(), storedWidgets, nextId)) {
        std::filesystem::remove_all(assetsPath, ec);
        error = L"No se pudo guardar la configuración del diseño.";
        return false;
    }
    return true;
}

bool DesktopStore::Load(const std::wstring& name, std::vector<ClockConfig>& widgets, std::wstring& error) {
    if (!IsSafeName(name)) {
        error = L"El nombre del diseño no es válido.";
        return false;
    }
    std::uint32_t nextId = 1;
    if (!ConfigStore::LoadFromFile(GetDesignPath(name).wstring(), widgets, nextId)) {
        error = L"No se pudo leer la configuración del diseño.";
        return false;
    }
    return true;
}

bool DesktopStore::Delete(const std::wstring& name, std::wstring& error) {
    if (!IsSafeName(name)) {
        error = L"El nombre del diseño no es válido.";
        return false;
    }
    std::error_code ec;
    const bool removed = std::filesystem::remove(GetDesignPath(name), ec);
    if (ec || !removed) {
        error = L"No se pudo borrar el diseño.";
        return false;
    }
    std::filesystem::remove_all(GetAssetsPath(name), ec);
    if (ec) {
        error = L"El diseño se borró, pero no se pudieron eliminar todas sus imágenes.";
        return false;
    }
    return true;
}

bool DesktopStore::Export(const std::wstring& name, const std::wstring& archivePath, std::wstring& error) {
    std::vector<ClockConfig> widgets;
    if (!Load(name, widgets, error)) {
        return false;
    }
    const std::wstring executable = FindRarExecutable(true);
    if (executable.empty()) {
        error = L"Para exportar archivos .rar necesitas tener WinRAR instalado y Rar.exe disponible en PATH.";
        return false;
    }

    TempDirectory temp(L"VoidShellDesktopExport_");
    if (temp.path().empty()) {
        error = L"No se pudo preparar el archivo temporal de exportación.";
        return false;
    }
    std::vector<ClockConfig> portableWidgets = widgets;
    if (!CopyImageAssets(portableWidgets, temp.path(), error)) {
        return false;
    }
    for (auto& widget : portableWidgets) {
        if (!widget.imagePath.empty()) {
            widget.imagePath = std::filesystem::path(widget.imagePath).filename().wstring();
        }
        if (!widget.appIconImagePath.empty()) {
            widget.appIconImagePath = std::filesystem::path(widget.appIconImagePath).filename().wstring();
        }
    }
    if (!ConfigStore::SaveToFile((temp.path() / L"config.ini").wstring(), portableWidgets,
            static_cast<std::uint32_t>(portableWidgets.size() + 1))) {
        error = L"No se pudo crear la configuración exportable.";
        return false;
    }

    std::error_code ec;
    std::filesystem::remove(archivePath, ec);
    const std::wstring args = L"a -r -ep1 " + QuoteArgument(archivePath) + L" " + QuoteArgument((temp.path() / L"*").wstring());
    return RunRar(executable, args, error);
}

bool DesktopStore::Import(const std::wstring& archivePath, std::wstring& error) {
    const std::wstring executable = FindRarExecutable(false);
    if (executable.empty()) {
        error = L"Para importar archivos .rar necesitas tener WinRAR o UnRAR disponible en PATH.";
        return false;
    }

    TempDirectory temp(L"VoidShellDesktopImport_");
    if (temp.path().empty()) {
        error = L"No se pudo preparar la carpeta temporal de importación.";
        return false;
    }
    const std::wstring args = L"e -o+ " + QuoteArgument(archivePath) + L" " + QuoteArgument(temp.path().wstring() + L"\\");
    if (!RunRar(executable, args, error)) {
        return false;
    }

    const auto configPath = temp.path() / L"config.ini";
    std::vector<ClockConfig> widgets;
    std::uint32_t nextId = 1;
    if (!ConfigStore::LoadFromFile(configPath.wstring(), widgets, nextId)) {
        error = L"El archivo .rar no contiene un config.ini válido de VoidShell.";
        return false;
    }
    if (!ResolvePackageImages(widgets, temp.path(), error)) {
        return false;
    }

    std::wstring baseName = std::filesystem::path(archivePath).stem().wstring();
    if (!IsSafeName(baseName)) {
        baseName = L"Diseño importado";
    }
    std::wstring name = baseName;
    for (unsigned int suffix = 2; ; ++suffix) {
        std::error_code ec;
        if (!std::filesystem::exists(GetDesignPath(name), ec)) {
            break;
        }
        name = baseName + L" (" + std::to_wstring(suffix) + L")";
    }
    return Save(name, widgets, error);
}

} // namespace voidshell
