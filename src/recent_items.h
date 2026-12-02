#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <thread>

// 一条最近使用记录：目标是真实本地路径，name 为显示名
struct RecentEntry {
    QString path;
    QString name;
};

/**
 * 最近文件 / 最近文件夹采集器。
 *
 * 在工作线程里读取 Windows 的 Recent 快捷方式（.lnk）与 RecentDocs 注册表 MRU，
 * 不占用 UI 线程；结果经 finished() 信号回到 UI 线程。
 * 与热搜抓取器一样做防重入和线程回收，避免连续刷新导致进程退出。
 */
class RecentFetcher : public QObject {
    Q_OBJECT
public:
    explicit RecentFetcher(QObject* parent = nullptr);
    ~RecentFetcher() override;

    static bool isEnabled();
    static int  limit();

    void fetch();
    void stop();

signals:
    void finished(const QVector<RecentEntry>& files,
                  const QVector<RecentEntry>& folders);

private:
    void workerRun();

    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_running{ false };
    std::thread m_worker;
};
