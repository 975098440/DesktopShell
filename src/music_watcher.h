#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

// 当前播放器正在播放的曲目信息
struct NowPlaying {
    QString  title;
    QString  player;
    quintptr hwnd = 0;
    bool     playing = true;   // 由 SMTC 读取的播放状态；未知时按播放处理

    bool valid() const { return hwnd != 0 && !title.isEmpty(); }
};

/**
 * 正在播放检测器。
 *
 * 通过枚举可见窗口的标题与进程名识别常用音乐播放器（网易云音乐、QQ音乐、
 * Spotify 等），无需第三方 SDK。检测是同步的轻量操作，由视图用 QTimer 定时调用；
 * 播放器进程列表可在 ini 的 [musicGroup] players 中扩展。
 */
class MusicWatcher : public QObject {
    Q_OBJECT
public:
    explicit MusicWatcher(QObject* parent = nullptr);

    static bool isEnabled();
    static QStringList playerProcesses();
    static int intervalMs();

    // 同步采样当前播放曲目；未检测到播放器时返回无效结果
    NowPlaying poll() const;

    // 单击曲目时把对应播放器窗口置前
    static void focusWindow(quintptr hwnd);

    // 从 SMTC 读取当前是否有会话正在播放（用于歌词暂停/续播）
    static bool isPlaying();
};
