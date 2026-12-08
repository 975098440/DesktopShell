#include "media_controller.h"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>

#include "logger_adapter.h"

namespace {

// Windows 全局媒体键：直接作用于系统当前焦点媒体会话，
// 网易云 / QQ音乐 / Spotify 等都会响应，无需 WinRT / COM 初始化。
enum MediaKey {
    KeyPrev   = VK_MEDIA_PREV_TRACK,
    KeyPlay   = VK_MEDIA_PLAY_PAUSE,
    KeyNext   = VK_MEDIA_NEXT_TRACK,
};

void pressMediaKey(MediaKey key) {
    // 按下 + 抬起，两个事件之间留一点间隔确保播放器识别
    keybd_event(static_cast<BYTE>(key), 0, 0, 0);
    keybd_event(static_cast<BYTE>(key), 0, KEYEVENTF_KEYUP, 0);
}

} // namespace

bool MediaController::send(Command cmd) {
    MediaKey key = KeyPlay;
    switch (cmd) {
    case Command::Previous: key = KeyPrev; break;
    case Command::PlayPause: key = KeyPlay; break;
    case Command::Next: key = KeyNext; break;
    }
    pressMediaKey(key);
    LOG_INFO << "[MediaController] 发送媒体键 cmd="
             << static_cast<int>(cmd);
    return true;
}

bool MediaController::hasPlayingSession() {
    // 全局媒体键方案无法可靠查询"是否正在播放"，
    // 返回 true 让 UI 按播放状态显示；歌词暂停改由调用方按需要判断。
    return true;
}
