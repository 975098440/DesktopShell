#pragma once

#include <QObject>
#include <QStringList>

#include <windows.h>

#include <atomic>
#include <thread>
#include <vector>

/**
 * 桌面目录的条目级变更监控（ReadDirectoryChangesW）。
 *
 * 为什么不用 SHChangeNotifyRegister：
 *   - 它依赖 Shell 把 WM_APP 消息投递到窗口，Qt 的 nativeEvent /
 *     QAbstractNativeEventFilter 在很多情况下收不到该消息。
 *   - ReadDirectoryChangesW 直接从文件系统拿变更流，能给出具体文件名与
 *     动作（ADD / REMOVE / RENAMED_OLD / RENAMED_NEW / MODIFIED），
 *     不依赖 Explorer 是否发出 Shell 通知。
 *
 * 每个目录一个工作线程阻塞等待，变更时把路径列表用 QueuedConnection
 * 发回 UI 线程；UI 线程据此做增量更新，而不是全量 reload。
 */
class DesktopDirWatcher : public QObject {
    Q_OBJECT
public:
    explicit DesktopDirWatcher(QObject* parent = nullptr);
    ~DesktopDirWatcher() override;

    void start(const QStringList& dirs);
    void stop();

signals:
    void itemsChanged(const QStringList& paths);

private:
    struct WatchContext {
        QString dir;
        HANDLE  hDir = nullptr;
        HANDLE  hThread = nullptr;    // std::thread::native_handle()，用于取消同步 I/O
        std::atomic<bool> stop{ false };
        std::thread thread;
    };

    void watchThread(WatchContext* ctx);
    static QStringList parseNotifications(
        const QString& dir, const QByteArray& buffer, DWORD bytes);

    std::vector<std::unique_ptr<WatchContext>> m_contexts;
    std::atomic<bool> m_started{ false };
};
