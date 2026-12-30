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
    set_source_files_properties(src/core/MediaMonitor.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
    target_link_options(VoidShell PRIVATE /MANIFEST:NO)
endif()

target_link_libraries(VoidShell PRIVATE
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
    windowsapp
)
