#pragma once

// Windows SDK / Qt 会定义 ERROR、DEBUG 等宏，与 Tools 库 Logger.h 的
// LogLevel 枚举（ERROR/DEBUG）冲突。先让 Qt 引入 windows.h，再解除冲突宏，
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

#include <Tools/Logger.h>
