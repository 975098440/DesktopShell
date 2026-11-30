cmake_minimum_required(VERSION 3.16)
project(DesktopShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 优先 Qt6，找不到就退回 Qt5
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)

add_executable(DesktopShell WIN32
    src/main.cpp
    src/native_desktop.cpp
    src/desktop_window.cpp
    src/desktop_view.cpp
    src/desktop_delegate.cpp
    src/group_source.cpp
    src/group_registry.cpp
    src/group_layout.cpp
    src/autostart.cpp
    src/shell_utils.cpp
    src/wallpaper_settings.cpp
    src/native_desktop.h
    src/desktop_window.h
    src/desktop_view.h
    src/desktop_delegate.h
    src/group_model.h
    src/group_source.h
    src/group_registry.h
    src/group_layout.h
    src/autostart.h
    src/shell_utils.h
    src/wallpaper_settings.h
)

target_include_directories(DesktopShell PRIVATE src)

target_link_libraries(DesktopShell PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    shell32 user32 ole32 shlwapi
)

if(MSVC)
    target_compile_options(DesktopShell PRIVATE /utf-8 /W4 /permissive-)
endif()
