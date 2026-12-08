#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <QHash>

// 一行歌词：时间戳（毫秒）+ 文本
struct LyricLine {
    qint64  timeMs = 0;
    QString text;
};

struct LyricsData {
    QString title;                 // 归一化后的查询 key（"歌名 - 歌手"）
    QVector<LyricLine> lines;
    bool valid() const { return !lines.isEmpty(); }
};

/**
 * 网易云歌词抓取器。
 *
 * 工作线程里：按「歌名 歌手」搜索拿到 song id -> 拉 LRC -> 解析成带时间戳的行。
 * 结果缓存到 exe 目录下的 lyrics_cache/，下次同曲直接从缓存读，不联网。
 * 主线程调用 fetch("歌名 - 歌手")，结果通过 lyricsReady 信号异步返回。
 */
class LyricsFetcher : public QObject {
    Q_OBJECT
public:
    explicit LyricsFetcher(QObject* parent = nullptr);

    // 异步抓取；results 通过 lyricsReady 返回。同一 key 正在抓取时重复调用会被忽略。
    void fetch(const QString& query);

    // 同步读取本地缓存（UI 线程可安全调用，无网络）
    LyricsData loadCache(const QString& query) const;

signals:
    void lyricsReady(const LyricsData& data);

private:
    QHash<QString, bool> m_pending;  // 正在抓取的 key
};
