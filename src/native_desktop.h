#pragma once

#include <windows.h>
#include <QObject>

/**
 * 负责和 Windows 原生桌面打交道：
 *  1. 找到 Explorer 桌面窗口（Progman / WorkerW / SHELLDLL_DefView / SysListView32）
 *  2. 隐藏原生桌面图标（ShowWindow(SW_HIDE)）
 *  3. 把自己的 Qt 窗口挂到桌面层级（SetParent 到 WorkerW）
 *  4. 监视 explorer 重启，一旦原生图标恢复就再次隐藏并重新挂载
 *
 * 策略说明：保留 Explorer 壁纸层不动，只关掉图标列表。这样壁纸、多显示器、
 * 壁纸切换都由系统自己处理，稳定性最好。
 */
class NativeDesktop : public QObject {
    Q_OBJECT
public:
    static NativeDesktop* instance();

    // 返回 false 表示没找到 Explorer 桌面（比如 explorer 没跑）
    bool attach(HWND ourWindow);
    // 恢复原生图标并把窗口从桌面层摘下来，退出时调用
    void detach();
    bool isAttached() const { return m_attached; }

signals:
    void nativeIconsReappeared();

private:
    explicit NativeDesktop(QObject* parent = nullptr);
    void timerEvent(QTimerEvent* event) override;
    void tick();                 // 定时巡检：原生图标是否又出现了
    HWND findDesktopListView() const;
    HWND findWorkerW() const;
    void hideNativeIcons();
    void showNativeIcons();

private:
    HWND m_ourWindow = nullptr;
    HWND m_listView  = nullptr;
    bool m_attached  = false;
    int  m_tid       = 0;        // 巡检定时器 id
};

// 供本模块内部使用的窗口枚举回调
BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam);
BOOL CALLBACK enumChildProc(HWND hwnd, LPARAM lParam);
