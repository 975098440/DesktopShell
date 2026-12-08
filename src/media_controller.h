#pragma once

#include <QString>

/**
 * Windows 媒体会话控制（GSMTC / Windows.Media.Control）。
 *
 * 只负责「控制」，不负责读取曲目信息：网易云音乐不往 SMTC 填元数据，
 * 曲目仍由 MusicWatcher 从窗口标题识别。这里实测网易云会话的
 * IsPreviousEnabled / IsPauseEnabled / IsNextEnabled 均为 true，
 * 因此可以稳定地发送上一首 / 播放暂停 / 下一首。
 *
 * 所有调用都同步完成（.get()），仅供 UI 线程在按钮点击时调用。
 */
class MediaController {
public:
    enum class Command { Previous, PlayPause, Next };

    // 找到正在播放的媒体会话（优先 Playing 状态）并发送命令。
    // 返回 false 表示没有可用会话或命令被拒绝。
    static bool send(Command cmd);

    // 当前是否存在处于播放状态的媒体会话（用于按钮可用性提示）
    static bool hasPlayingSession();
};
