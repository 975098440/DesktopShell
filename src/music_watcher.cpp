#include "music_watcher.h"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QSettings>

#include "logger_adapter.h"

namespace {

QString settingsFile() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

// 从窗口标题里去掉播放器品牌尾巴，例如
// "歌曲 - 歌手 - 网易云音乐" -> "歌曲 - 歌手"
QString cleanTitle(const QString& raw) {
    QString t = raw.trimmed();
    if (t.isEmpty()) return t;

    static const QStringList markers = {
        QStringLiteral("网易云音乐"), QStringLiteral("NetEase Cloud Music"),
        QStringLiteral("CloudMusic"), QStringLiteral("网易云"),
        QStringLiteral("QQ音乐"), QStringLiteral("QQMusic"),
        QStringLiteral("酷狗音乐"), QStringLiteral("Kugou"),
        QStringLiteral("酷我音乐"), QStringLiteral("Kuwo"),
        QStringLiteral("Spotify"), QStringLiteral("iTunes"),
        QStringLiteral("Windows Media Player"), QStringLiteral("foobar2000"),
        QStringLiteral("音乐"), QStringLiteral("Music")
    };

    QStringList parts = t.split(QLatin1String(" - "));
    if (parts.size() > 1) {
        const QString last = parts.last().trimmed();
        for (const QString& m : markers) {
            if (last.contains(m, Qt::CaseInsensitive)) {
                parts.removeLast();
                t = parts.join(QLatin1String(" - "));
                break;
            }
        }
    }
    for (const QString& m : markers) {
        if (t.compare(m, Qt::CaseInsensitive) == 0) return QString();
    }
    return t;
}

struct EnumContext {
    QStringList players;
    QString     bestTitle;
    QString     bestPlayer;
    HWND        bestHwnd = nullptr;
    int         bestScore = -1;
};

BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lparam) {
    EnumContext* ctx = reinterpret_cast<EnumContext*>(lparam);
    if (!::IsWindowVisible(hwnd)) return TRUE;

    const int len = ::GetWindowTextLengthW(hwnd);
    if (len <= 0) return TRUE;
    QString title(static_cast<int>(len) + 1, QChar());
    ::GetWindowTextW(hwnd, reinterpret_cast<wchar_t*>(title.data()), len + 1);
    title.resize(len);

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return TRUE;

    QString processName;
    wchar_t exe[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    if (::QueryFullProcessImageNameW(process, 0, exe, &size))
        processName = QFileInfo(QString::fromWCharArray(exe)).fileName().toLower();
    ::CloseHandle(process);

    if (!ctx->players.contains(processName)) return TRUE;

    const QString cleaned = cleanTitle(title);
    if (cleaned.isEmpty()) return TRUE;

    // 带 "歌曲 - 歌手" 结构的标题优先，其次取更长的标题
    const int score = cleaned.size() + (cleaned.contains(QLatin1String(" - ")) ? 100 : 0);
    if (score > ctx->bestScore) {
        ctx->bestScore = score;
        ctx->bestTitle = cleaned;
        ctx->bestPlayer = processName;
        ctx->bestHwnd = hwnd;
    }
    return TRUE;
}

} // namespace

MusicWatcher::MusicWatcher(QObject* parent) : QObject(parent) {}

bool MusicWatcher::isEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("musicGroup/enabled"), true).toBool();
}

QStringList MusicWatcher::playerProcesses() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    const QStringList defaults = {
        QStringLiteral("cloudmusic.exe"), QStringLiteral("qqmusic.exe"),
        QStringLiteral("spotify.exe"), QStringLiteral("kugou.exe"),
        QStringLiteral("kuwo.exe"), QStringLiteral("itunes.exe"),
        QStringLiteral("foobar2000.exe"), QStringLiteral("wmplayer.exe"),
        QStringLiteral("music.exe")
    };
    const QStringList configured =
        s.value(QLatin1String("musicGroup/players"), defaults).toStringList();
    QStringList out;
    for (const QString& p : configured) {
        const QString lower = p.trimmed().toLower();
        if (!lower.isEmpty() && !out.contains(lower)) out.append(lower);
    }
    return out;
}

int MusicWatcher::intervalMs() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return qBound(1000, s.value(QLatin1String("musicGroup/intervalMs"), 3000).toInt(),
                  60000);
}

NowPlaying MusicWatcher::poll() const {
    EnumContext ctx;
    ctx.players = playerProcesses();
    ::EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&ctx));

    NowPlaying result;
    if (ctx.bestHwnd && !ctx.bestTitle.isEmpty()) {
        result.title = ctx.bestTitle;
        result.player = ctx.bestPlayer;
        result.hwnd = reinterpret_cast<quintptr>(ctx.bestHwnd);
    }
    return result;
}

void MusicWatcher::focusWindow(quintptr hwnd) {
    if (!hwnd) return;
    HWND h = reinterpret_cast<HWND>(hwnd);
    if (!::IsWindow(h)) return;
    ::ShowWindow(h, SW_RESTORE);
    ::BringWindowToTop(h);
    ::SetForegroundWindow(h);
}
