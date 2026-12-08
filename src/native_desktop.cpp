#include "native_desktop.h"

#include <QDebug>
#include <QCoreApplication>
#include <QProcess>
#include <QStringList>

namespace {

// 枚举顶层窗口，找到含有 SHELLDLL_DefView 的那个 WorkerW
struct DefViewFinder {
    HWND defView = nullptr;
    HWND workerW = nullptr;
};

} // namespace

BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* finder = reinterpret_cast<DefViewFinder*>(lParam);
    HWND dv = ::FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
    if (dv) {
        finder->defView = dv;
        finder->workerW = hwnd;
        return FALSE; // 停止枚举
    }
    return TRUE;
}

BOOL CALLBACK enumChildProc(HWND hwnd, LPARAM lParam) {
    wchar_t cls[128] = {};
    ::GetClassNameW(hwnd, cls, 128);
    if (::lstrcmpW(cls, L"SysListView32") == 0) {
        *reinterpret_cast<HWND*>(lParam) = hwnd;
        return FALSE;
    }
    return TRUE;
}

// 枚举主/副屏任务栏窗口，发现被隐藏就恢复显示。
static BOOL CALLBACK showTaskbarProc(HWND hwnd, LPARAM lParam) {
    wchar_t cls[128] = {};
    ::GetClassNameW(hwnd, cls, 128);
    const bool isTray = ::lstrcmpW(cls, L"Shell_TrayWnd") == 0 ||
                        ::lstrcmpW(cls, L"Shell_SecondaryTrayWnd") == 0;
    if (!isTray) return TRUE;

    int* restored = reinterpret_cast<int*>(lParam);
    if (!::IsWindowVisible(hwnd)) {
        ::ShowWindow(hwnd, SW_SHOW);
        ++(*restored);
    }
    return TRUE;
}

// 枚举所有包含 SHELLDLL_DefView 的顶层窗口（Progman / WorkerW），
// 把里面的 SysListView32 全部恢复显示。不依赖任何缓存句柄。
static BOOL CALLBACK restoreIconsProc(HWND hwnd, LPARAM lParam) {
    int* shown = reinterpret_cast<int*>(lParam);
    HWND defView = ::FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
    if (!defView) return TRUE;
    HWND listView = nullptr;
    ::EnumChildWindows(defView, enumChildProc, reinterpret_cast<LPARAM>(&listView));
    if (listView && ::IsWindow(listView)) {
        ::ShowWindow(listView, SW_SHOW);
        ++(*shown);
    }
    return TRUE;
}

void restoreNativeIconsFromAnyProcess() {
    int shown = 0;
    ::EnumWindows(restoreIconsProc, reinterpret_cast<LPARAM>(&shown));
    if (shown == 0) {
        // 兜底：EnumWindows 没命中时直接找 Progman
        HWND progman = ::FindWindowW(L"Progman", nullptr);
        if (progman) restoreIconsProc(progman, reinterpret_cast<LPARAM>(&shown));
    }
}

NativeDesktop::NativeDesktop(QObject* parent) : QObject(parent) {
    // 每 2 秒巡检一次：explorer 重启 / 用户按 Win+D 都可能让原生图标恢复
    m_tid = startTimer(2000);
}

NativeDesktop* NativeDesktop::instance() {
    static NativeDesktop* self = new NativeDesktop();
    return self;
}

HWND NativeDesktop::findDesktopListView() const {
    // 路径 1：Progman -> SHELLDLL_DefView -> SysListView32（老系统常见）
    HWND progman = ::FindWindowW(L"Progman", nullptr);
    HWND defView = progman ? ::FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;

    // 路径 2：Win10/11 通常是 WorkerW -> SHELLDLL_DefView -> SysListView32
    if (!defView) {
        DefViewFinder finder;
        ::EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&finder));
        defView = finder.defView;
    }
    if (!defView) return nullptr;

    HWND listView = nullptr;
    ::EnumChildWindows(defView, enumChildProc, reinterpret_cast<LPARAM>(&listView));
    return listView;
}

HWND NativeDesktop::findWorkerW() const {
    DefViewFinder finder;
    ::EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&finder));
    if (finder.workerW) return finder.workerW;

    // 兜底：直接用 Progman
    return ::FindWindowW(L"Progman", nullptr);
}

void NativeDesktop::hideNativeIcons() {
    if (m_listView && ::IsWindow(m_listView)) {
        ::ShowWindow(m_listView, SW_HIDE);
    }
}

void NativeDesktop::showNativeIcons() {
    if (m_listView && ::IsWindow(m_listView)) {
        ::ShowWindow(m_listView, SW_SHOW);
    }
}

void NativeDesktop::ensureTaskbarVisible() {
    int restored = 0;
    ::EnumWindows(showTaskbarProc, reinterpret_cast<LPARAM>(&restored));
    if (restored > 0) {
        qInfo() << "[NativeDesktop] 已恢复被隐藏的系统任务栏，数量=" << restored;
    }
}

bool NativeDesktop::attach(HWND ourWindow) {
    if (!ourWindow) return false;

    m_listView = findDesktopListView();
    if (!m_listView) {
        qWarning() << "[NativeDesktop] 找不到 Explorer 桌面图标列表，attach 失败";
        return false;
    }

    // 1) 隐藏原生图标（只动图标列表，绝不动任务栏）
    hideNativeIcons();

    // 1.5) 明确恢复系统任务栏：桌面壳只接管图标层。
    // 某些环境下 explorer 重启 / 层级重建会让任务栏被连带隐藏，
    // 接管时主动确认一次，保证开始菜单/托盘始终可用。
    ensureTaskbarVisible();

    // 2) 不做 SetParent（会触发 Qt::Tool 的 SaveBits 离屏绘制，内容不落屏）。
    //    窗口标志里的 WindowStaysOnBottomHint 让它保持在普通窗口底层，
    //    而所有顶层窗口天然在壁纸之上——正好是桌面图标该在的位置。

    m_ourWindow = ourWindow;
    m_attached = true;

    // 启动独立守护进程：调试器停止 / 崩溃 / 任务管理器杀进程时，
    // 本进程内的 aboutToQuit / 析构都不会执行，只有外部进程能恢复图标。
    // 守护进程只等本进程句柄变为有信号，然后恢复桌面图标并自行退出。
    const QString exePath = QCoreApplication::applicationFilePath();
    if (!exePath.isEmpty()) {
        QProcess::startDetached(
            exePath,
            QStringList{ QStringLiteral("--restore-watchdog"),
                         QString::number(::GetCurrentProcessId()) });
    }

    qInfo() << "[NativeDesktop] 已接管桌面，原生图标已隐藏";
    return true;
}

void NativeDesktop::detach() {
    if (!m_attached) return;

    // 不用缓存的 m_listView：explorer 可能在运行期间重启过，缓存句柄已失效。
    // 重新枚举所有 DefView，保证真正把可见的图标列表恢复出来。
    restoreNativeIconsFromAnyProcess();

    // 从桌面层摘下来，恢复成普通顶层窗口，避免退出时残留
    m_attached = false;
    m_ourWindow = nullptr;
    m_listView = nullptr;
    qInfo() << "[NativeDesktop] 已恢复原生桌面";
}

void NativeDesktop::tick() {
    if (!m_attached) return;

    // 持续守护任务栏：一旦被 explorer 重启 / 其他程序藏掉就恢复。
    ensureTaskbarVisible();

    HWND current = findDesktopListView();

    // explorer 重启后句柄变了，重新找到并隐藏
    if (!current || current != m_listView) {
        m_listView = current;
        if (m_listView) {
            hideNativeIcons();
            emit nativeIconsReappeared();
        }
        return;
    }

    // 句柄没变但被 explorer 显示出来了（例如 Win+D），再次隐藏
    if (::IsWindowVisible(m_listView)) {
        hideNativeIcons();
        emit nativeIconsReappeared();
    }
}

void NativeDesktop::timerEvent(QTimerEvent* event) {
    Q_UNUSED(event);
    tick();
}
