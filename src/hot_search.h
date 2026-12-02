#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <thread>

/**
 * 网络热搜数据模型与多线程抓取器。
 *
 * - HotTopic 是一条热搜（平台 / 标题 / 链接 / 热度文本 / 排名）。
 * - HotSearchFetcher 在工作线程里并发请求各平台 API，解析 JSON 后
 *   通过 finished() 信号把结果投递回 UI 线程。
 * - 抓取结果缓存到本地 JSON，启动后先显示缓存，再后台刷新。
 * - 全过程用 Tools 库的 LOG_* 宏输出日志。
 */
struct HotTopic {
    QString platform;   // 平台 id，如 weibo
    QString title;
    QString url;
    QString hotText;    // 已格式化，如 "112万" / "2439万热度"
    int     rank = 0;   // 平台内排名，从 1 开始
};

class HotSearchFetcher : public QObject {
    Q_OBJECT
public:
    explicit HotSearchFetcher(QObject* parent = nullptr);
    ~HotSearchFetcher() override;

    // 各平台配置（ini [hotSearch] platforms=weibo,zhihu,toutiao）
    static QStringList configuredPlatforms();
    static QString platformTitle(const QString& id);
    static QString platformColor(const QString& id);
    static int     defaultLimit();
    static int     refreshMinutes();
    static bool    isEnabled();
    static QString cacheFilePath();

    // 启动后台抓取（内部已做防重入；结果经 finished 信号回到 UI 线程）
    void fetch();
    void stop();

    // 缓存读写（只在 UI 线程调用）
    QVector<HotTopic> loadCache() const;
    void saveCache(const QVector<HotTopic>& topics) const;

signals:
    void finished(const QVector<HotTopic>& topics);

private:
    void workerRun(QStringList platforms);
    static QVector<HotTopic> fetchOne(const QString& platform, int limit);
    static QVector<HotTopic> parseJson(const QString& platform,
                                       const QByteArray& bytes, int limit);

    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_running{ false };
    std::thread m_worker;
};
