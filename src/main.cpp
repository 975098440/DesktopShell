#include <windows.h>

#include <cstdlib>
#include <cstring>

#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QFileInfo>
#include <QFont>
#include <QDebug>

#include "desktop_window.h"
#include "native_desktop.h"
#include "wallpaper_settings.h"

#include "logger_adapter.h"

namespace {
// 单实例互斥量：防止开机自启时重复拉起多个进程
const wchar_t* kMutexName = L"Local\\DesktopShell_SingleInstance_7F3A9C";

// 守护进程模式：等待被监视的主进程退出，然后恢复 Explorer 原生桌面图标。
// 必须放在单实例互斥判断之前，否则守护进程会被误判为第二个实例而静默退出。
bool parseWatchdogArgs(int argc, char* argv[], DWORD& pid) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--restore-watchdog") == 0 && i + 1 < argc) {
            pid = static_cast<DWORD>(std::strtoul(argv[i + 1], nullptr, 10));
            return pid != 0;
        }
    }
    return false;
}
} // namespace

// QML/RHI 隔离验证分支（前向声明，见 qml_probe.cpp）
int runQmlProbe(int argc, char* argv[]);

int main(int argc, char* argv[]) {
    // Qt Quick 场景图强制走 D3D11 RHI，避免退回软件后端。
    // 允许用 DESKTOP_SHELL_RHI 覆盖，便于在无 D3D11 环境下诊断。
    if (qgetenv("DESKTOP_SHELL_RHI").isEmpty())
        qputenv("QSG_RHI_BACKEND", "d3d11");

    // 隔离验证：QQuickWindow 在置底透明窗口下能否创建 RHI(D3D11) 上下文
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--qml-probe") == 0 ||
            std::strcmp(argv[i], "--qml-probe-noparent") == 0 ||
            std::strcmp(argv[i], "--qml-probe-load") == 0 ||
            std::strcmp(argv[i], "--qml-probe-single") == 0 ||
            std::strcmp(argv[i], "--qml-probe-video") == 0) {
            return runQmlProbe(argc, argv);
        }
    }

    DWORD watchedPid = 0;
    if (parseWatchdogArgs(argc, argv, watchedPid)) {
        HANDLE hProcess = ::OpenProcess(SYNCHRONIZE, FALSE, watchedPid);
        if (hProcess) {
            ::WaitForSingleObject(hProcess, INFINITE);
            ::CloseHandle(hProcess);
        }
        restoreNativeIconsFromAnyProcess();
        return 0;
    }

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
    Logger::getInstance().init(DESKTOP_SHELL_LOG_DEBUG, logPath);
    LOG_INFO << "========== DesktopShell 启动 ==========";

    // 显式使用中文字体，避免某些系统上默认字体缺少中文字形导致乱码/方框
    QFont uiFont;
    uiFont.setFamilies({ QStringLiteral("Microsoft YaHei UI"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("SimHei") });
    uiFont.setPixelSize(12);
    app.setFont(uiFont);

    app.setQuitOnLastWindowClosed(false);   // 桌面窗口常驻

    // 启动时校验上次壁纸配置是否有效（桌面壳自绘，绝不改动 Windows 系统壁纸）。
    // 真正的绘制在 DesktopView::applyWallpaperBackground() 中读取同一配置完成。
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
