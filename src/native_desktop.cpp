#include "native_desktop.h"

#include <QDebug>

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

bool NativeDesktop::attach(HWND ourWindow) {
    if (!ourWindow) return false;

    m_listView = findDesktopListView();
    if (!m_listView) {
        qWarning() << "[NativeDesktop] 找不到 Explorer 桌面图标列表，attach 失败";
        return false;
    }

    // 1) 隐藏原生图标
    hideNativeIcons();

    // 2) 不做 SetParent（会触发 Qt::Tool 的 SaveBits 离屏绘制，内容不落屏）。
    //    窗口标志里的 WindowStaysOnBottomHint 让它保持在普通窗口底层，
    //    而所有顶层窗口天然在壁纸之上——正好是桌面图标该在的位置。

    m_ourWindow = ourWindow;
    m_attached = true;
    qInfo() << "[NativeDesktop] 已接管桌面，原生图标已隐藏";
    return true;
}

void NativeDesktop::detach() {
    if (!m_attached) return;

    showNativeIcons();

    // 从桌面层摘下来，恢复成普通顶层窗口，避免退出时残留
    m_attached = false;
    m_ourWindow = nullptr;
    m_listView = nullptr;
    qInfo() << "[NativeDesktop] 已恢复原生桌面";
}

void NativeDesktop::tick() {
    if (!m_attached) return;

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
