cmake_minimum_required(VERSION 3.20)
project(VoidShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(VoidShell WIN32
    src/main.cpp
    src/app/VoidShellApp.cpp
    src/core/ConfigStore.cpp
    src/core/DesktopStore.cpp
    src/core/DesktopHost.cpp
    src/core/IconGridManager.cpp
    src/core/MediaMonitor.cpp
    src/core/WinEventWatcher.cpp
    src/ui/LayeredWidget.cpp
    src/ui/ColorPickerDialog.cpp
    src/ui/TrayIcon.cpp
    src/ui/WidgetManagerWindow.cpp
    src/widgets/AppWidget.cpp
    src/widgets/CalendarWidget.cpp
    src/widgets/ClockWidget.cpp
    src/widgets/Cards.cpp
    src/widgets/ImageWidget.cpp
    src/widgets/MusicWidget.cpp
)

target_include_directories(VoidShell PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_definitions(VoidShell PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(VoidShell PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /utf-8
    )
    set(_media_opts "/bigobj")
    set(_win_sdk_ver "$ENV{WindowsSDKVersion}")
    if(NOT _win_sdk_ver AND CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
        set(_win_sdk_ver "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
    endif()
    string(REGEX REPLACE "[/\\\\]+$" "" _win_sdk_ver "${_win_sdk_ver}")
    if(_win_sdk_ver AND _win_sdk_ver VERSION_LESS "10.0.20348.0")
        list(APPEND _media_opts "/await" "/Zc:twoPhase-")
    endif()
    set_source_files_properties(src/core/MediaMonitor.cpp PROPERTIES COMPILE_OPTIONS "${_media_opts}")
    target_link_options(VoidShell PRIVATE /MANIFEST:NO)
endif()

target_link_libraries(VoidShell PRIVATE
    advapi32
    user32
    gdi32
    kernel32
    comctl32
    comdlg32
    dwmapi
    d2d1
    dwrite
    ole32
    shell32
    windowscodecs
    pdh
    windowsapp
)

add_library(VoidShellWallpapers SHARED src/shell/WallpaperCommand.cpp src/shell/WallpaperCommand.def)
target_compile_definitions(VoidShellWallpapers PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(VoidShellWallpapers PRIVATE ole32 shell32 shlwapi runtimeobject)
