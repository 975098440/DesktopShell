#include <windows.h>

#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QFileInfo>
#include <QFont>
#include <QDebug>

#include "desktop_window.h"
#include "wallpaper_settings.h"

#include "logger_adapter.h"

namespace {
// 单实例互斥量：防止开机自启时重复拉起多个进程
const wchar_t* kMutexName = L"Local\\DesktopShell_SingleInstance_7F3A9C";
}

int main(int argc, char* argv[]) {
    HANDLE hMutex = ::CreateMutexW(nullptr, TRUE, kMutexName);
    if (hMutex && ::GetLastError() == ERROR_ALREADY_EXISTS) {
        ::ReleaseMutex(hMutex);
        ::CloseHandle(hMutex);
        return 0;   // 已经在运行，静默退出
    }

    QApplication app(argc, argv);

    // 初始化日志系统（Tools 库）：级别 DEBUG，写入程序目录下的日志
    const std::string logPath =
        (QCoreApplication::applicationDirPath() + QLatin1String("/desktopshell.log"))
            .toStdString();
    Logger::getInstance().init(DEBUG, logPath);
    LOG_INFO << "========== DesktopShell 启动 ==========";

    // 显式使用中文字体，避免某些系统上默认字体缺少中文字形导致乱码/方框
    QFont uiFont;
    uiFont.setFamilies({ QStringLiteral("Microsoft YaHei UI"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("SimHei") });
    uiFont.setPixelSize(12);
    app.setFont(uiFont);

    app.setQuitOnLastWindowClosed(false);   // 桌面窗口常驻

    // 启动时按上次配置恢复壁纸（图片不存在时静默跳过）
    const WallpaperManager::Config wp = WallpaperManager::loadConfig();
    if (wp.autoApply && !wp.path.isEmpty() && QFileInfo::exists(wp.path)) {
        WallpaperManager::apply(wp.path, wp.style);
    }

    DesktopWindow window;
    window.show();

    // 挂到 Explorer 桌面层级，隐藏原生图标
    window.attachToDesktop();

    // 退出前恢复原生桌面（窗口析构里也会调 detach，这里兜底）
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] {
        NativeDesktop::instance()->detach();
        LOG_INFO << "========== DesktopShell 退出 ==========";
        Logger::getInstance().shutdown();
    });

    return app.exec();
}
