#pragma once

// 日志适配层。
//
// 默认使用 G:/shared/include/Tools 的 Logger 库（自带后台日志线程）。
// 别人机器上没有这个库时，在 CMake 配置时加 -DDESKTOP_SHELL_ENABLE_LOGGER=OFF，
// 或者干脆不提供库文件（会自动关闭），此时所有 LOG_* 变成空操作，
// 项目不再依赖 Tools 的头文件和 Logger.cpp。
//
// Windows SDK / Qt 会定义 ERROR、DEBUG 等宏，与 Tools 库 Logger.h 的
// LogLevel 枚举（ERROR/DEBUG）冲突。这里先让 Qt 引入 windows.h，再解除冲突宏，
// 最后包含 Logger.h，保证枚举值与 LOG_* 宏正常展开。
#include <QtGlobal>

#ifdef ERROR
#undef ERROR
#endif
#ifdef DEBUG
#undef DEBUG
#endif
#ifdef NONE
#undef NONE
#endif

#if defined(DESKTOP_SHELL_ENABLE_LOGGER) && DESKTOP_SHELL_ENABLE_LOGGER

#include <Tools/Logger.h>

// main.cpp 里的初始化级别；Tools 库里 DEBUG 是枚举值而不是宏。
#define DESKTOP_SHELL_LOG_DEBUG DEBUG

#else // 未启用 Logger：提供零成本的空实现，源码里无需到处写 #ifdef

#include <string>

class NullLogStream {
public:
    template <typename T>
    NullLogStream& operator<<(const T&) { return *this; }
};

class NullLogger {
public:
    static NullLogger& getInstance() {
        static NullLogger instance;
        return instance;
    }
    void init(int, const std::string&) {}
    void shutdown() {}
};

using Logger = NullLogger;

#define LOG_INFO    NullLogStream()
#define LOG_WARNING NullLogStream()
#define LOG_ERROR   NullLogStream()
#define LOG_DEBUG   NullLogStream()
#define DESKTOP_SHELL_LOG_DEBUG 0

#endif // DESKTOP_SHELL_ENABLE_LOGGER
