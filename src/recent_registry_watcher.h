#pragma once

#include <QObject>

#include <windows.h>

#include <atomic>
#include <thread>

/**
 * 监控注册表 HKCU\...\Explorer\RecentDocs\Folder 的变更。
 *
 * RegNotifyChangeKeyValue 是阻塞式 API，放到工作线程等待，变更时通过
 * Qt::QueuedConnection 把信号发回 UI 线程，避免在 UI 线程上等待。
 * 这就是"最近打开的文件夹"能即时更新的关键——它不走文件系统。
 */
class RecentRegistryWatcher : public QObject {
    Q_OBJECT
public:
    explicit RecentRegistryWatcher(QObject* parent = nullptr);
    ~RecentRegistryWatcher() override;

    void start();
    void stop();

signals:
    void changed();

private:
    void run();

    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_running{ false };
    std::thread m_thread;
};
