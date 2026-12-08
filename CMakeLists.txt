cmake_minimum_required(VERSION 3.16)
project(DesktopShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# ---------------------------------------------------------------- 日志开关
# 默认使用作者本机的 Tools/Logger；别人机器上没有这个库时会自动关闭，
# 也可以显式 -DDESKTOP_SHELL_ENABLE_LOGGER=OFF。关闭后 LOG_* 是空操作。
option(DESKTOP_SHELL_ENABLE_LOGGER "使用 Tools/Logger 库输出日志" ON)
set(DESKTOP_SHELL_LOGGER_HEADER "G:/shared/include/Tools/Logger.h"
    CACHE FILEPATH "Tools 库中 Logger.h 的路径")
set(DESKTOP_SHELL_LOGGER_SOURCE "G:/leetcode1/Tools/src/Logger.cpp"
    CACHE FILEPATH "Tools 库中 Logger.cpp 的路径")

if(DESKTOP_SHELL_ENABLE_LOGGER)
    if(NOT EXISTS "${DESKTOP_SHELL_LOGGER_HEADER}"
       OR NOT EXISTS "${DESKTOP_SHELL_LOGGER_SOURCE}")
        message(WARNING
            "未找到 Tools/Logger（HEADER=${DESKTOP_SHELL_LOGGER_HEADER}, "
            "SOURCE=${DESKTOP_SHELL_LOGGER_SOURCE}），自动禁用日志。"
            "可用 -DDESKTOP_SHELL_ENABLE_LOGGER=OFF 显式关闭此警告，"
            "或用 -DDESKTOP_SHELL_LOGGER_HEADER=... -DDESKTOP_SHELL_LOGGER_SOURCE=... 指定路径。")
        set(DESKTOP_SHELL_ENABLE_LOGGER OFF CACHE BOOL "" FORCE)
    endif()
endif()

# 优先 Qt6，找不到就退回 Qt5
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Concurrent Network Multimedia Quick Qml QuickWidgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Concurrent Network Multimedia Quick Qml QuickWidgets)

add_executable(DesktopShell WIN32
    src/main.cpp
    src/qml_probe.cpp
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
    src/hot_search.cpp
    src/recent_items.cpp
    src/recent_registry_watcher.cpp
    src/desktop_dir_watcher.cpp
    src/music_watcher.cpp
    src/media_controller.cpp
    src/lyrics_fetcher.cpp
    src/group_settings.cpp
    src/settings_dialog.cpp
    src/background_image.cpp
    src/qml_group_model.cpp
    src/qml_group_model.h
    resources/resources.qrc
    src/native_desktop.h
    src/desktop_window.h
    src/desktop_view.h
    src/desktop_delegate.h
    src/group_model.h
    src/visual_theme.h
    src/group_source.h
    src/group_registry.h
    src/group_layout.h
    src/autostart.h
    src/shell_utils.h
    src/wallpaper_settings.h
    src/hot_search.h
    src/recent_items.h
    src/recent_registry_watcher.h
    src/desktop_dir_watcher.h
    src/music_watcher.h
    src/media_controller.h
    src/lyrics_fetcher.h
    src/group_settings.h
    src/settings_dialog.h
    src/background_image.h
)

target_include_directories(DesktopShell PRIVATE src)

if(DESKTOP_SHELL_ENABLE_LOGGER)
    target_sources(DesktopShell PRIVATE
        "${DESKTOP_SHELL_LOGGER_HEADER}"
        "${DESKTOP_SHELL_LOGGER_SOURCE}"
    )
    get_filename_component(DESKTOP_SHELL_LOGGER_ROOT
        "${DESKTOP_SHELL_LOGGER_HEADER}" DIRECTORY)
    get_filename_component(DESKTOP_SHELL_LOGGER_PARENT
        "${DESKTOP_SHELL_LOGGER_ROOT}" DIRECTORY)
    target_include_directories(DesktopShell PRIVATE
        "${DESKTOP_SHELL_LOGGER_PARENT}"
        "${DESKTOP_SHELL_LOGGER_ROOT}"
    )
    target_compile_definitions(DesktopShell PRIVATE DESKTOP_SHELL_ENABLE_LOGGER=1)
else()
    message(STATUS "DesktopShell 日志已关闭（LOG_* 为空操作）")
endif()

target_link_libraries(DesktopShell PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Concurrent
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Multimedia
    Qt${QT_VERSION_MAJOR}::Quick
    Qt${QT_VERSION_MAJOR}::Qml
    Qt${QT_VERSION_MAJOR}::QuickWidgets
    d3d11 dxgi d3dcompiler
    shell32 user32 ole32 shlwapi winhttp advapi32 runtimeobject
)

if(MSVC)
    target_compile_options(DesktopShell PRIVATE /utf-8 /W4 /permissive-)
endif()
