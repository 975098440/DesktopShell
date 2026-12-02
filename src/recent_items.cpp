#include "recent_items.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

#include <windows.h>
#include <shobjidl.h>
#include <objidl.h>

#include "logger_adapter.h"

#include <algorithm>

namespace {

QString settingsFile() {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

// 解析 .lnk 到真实路径（COM 需在每个线程内单独初始化）
QString resolveShortcut(const QString& lnkPath) {
    static std::atomic<int> logged{ 0 };
    auto failed = [&](const char* stage, HRESULT hr) {
        if (logged++ < 3) {
            LOG_WARNING << "解析快捷方式失败 stage=" << stage
                        << " hr=" << static_cast<long>(hr)
                        << " path=" << lnkPath.toStdString();
        }
        return QString();
    };

    IShellLinkW* link = nullptr;
    HRESULT hr = ::CoCreateInstance(
        CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_IShellLinkW, reinterpret_cast<void**>(&link));
    if (FAILED(hr)) return failed("create", hr);

    QString result;
    IPersistFile* persist = nullptr;
    hr = link->QueryInterface(IID_IPersistFile,
                              reinterpret_cast<void**>(&persist));
    if (FAILED(hr)) {
        link->Release();
        return failed("query", hr);
    }

    const std::wstring wide = lnkPath.toStdWString();
    hr = persist->Load(wide.c_str(), STGM_READ);
    if (FAILED(hr)) {
        persist->Release();
        link->Release();
        return failed("load", hr);
    }

    wchar_t buffer[2048] = {};
    WIN32_FIND_DATAW wfd{};
    hr = link->GetPath(buffer, 2048, &wfd, SLGP_UNCPRIORITY);
    if (FAILED(hr)) {
        persist->Release();
        link->Release();
        return failed("getpath", hr);
    }
    result = QString::fromWCharArray(buffer);

    persist->Release();
    link->Release();
    return result;
}

void appendUnique(QVector<RecentEntry>& out, const QString& path, int limit) {
    if (path.isEmpty() || out.size() >= limit) return;
    const QString canonical = QFileInfo(path).canonicalFilePath();
    const QString target = canonical.isEmpty() ? path : canonical;
    if (!QFileInfo::exists(target)) return;
    for (const RecentEntry& e : out) {
        if (e.path.compare(target, Qt::CaseInsensitive) == 0) return;
    }
    RecentEntry e;
    e.path = target;
    e.name = QFileInfo(target).isDir()
           ? QFileInfo(target).fileName()
           : QFileInfo(target).completeBaseName();
    if (e.name.isEmpty()) e.name = target;
    out.append(e);
}

// Windows 资源管理器「最近的位置」MRU
void collectFolderMru(QVector<RecentEntry>& out, int limit) {
    HKEY key = nullptr;
    const LPCWSTR subKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\RecentDocs\\Folder";
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_READ, &key)
        != ERROR_SUCCESS) {
        return;
    }

    for (DWORD idx = 0; idx < 100 && out.size() < limit; ++idx) {
        wchar_t name[64] = {};
        DWORD nameLen = 64;
        DWORD type = 0;
        if (::RegEnumValueW(key, idx, name, &nameLen, nullptr, &type,
                            nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        if (type != REG_BINARY) continue;

        DWORD size = 0;
        if (::RegQueryValueExW(key, name, nullptr, nullptr, nullptr, &size)
            != ERROR_SUCCESS || size < 4 || size > 4096) {
            continue;
        }
        QByteArray data(static_cast<int>(size), Qt::Uninitialized);
        if (::RegQueryValueExW(key, name, nullptr, nullptr,
                               reinterpret_cast<BYTE*>(data.data()), &size)
            != ERROR_SUCCESS) {
            continue;
        }

        const ushort* words = reinterpret_cast<const ushort*>(data.constData());
        QString path;
        const int count = static_cast<int>(size) / 2;
        for (int i = 0; i < count; ++i) {
            if (words[i] == 0) break;
            path.append(QChar(words[i]));
        }
        if (!path.isEmpty() && QFileInfo(path).isDir())
            appendUnique(out, path, limit);
    }
    ::RegCloseKey(key);
}

} // namespace

RecentFetcher::RecentFetcher(QObject* parent) : QObject(parent) {}
RecentFetcher::~RecentFetcher() { stop(); }

bool RecentFetcher::isEnabled() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return s.value(QLatin1String("recentGroups/enabled"), true).toBool();
}

int RecentFetcher::limit() {
    QSettings s(settingsFile(), QSettings::IniFormat);
    return qBound(1, s.value(QLatin1String("recentGroups/limit"), 12).toInt(), 50);
}

void RecentFetcher::fetch() {
    if (!isEnabled()) return;
    if (m_running.load()) {
        LOG_INFO << "上一轮最近记录采集尚未结束，跳过本次请求";
        return;
    }
    if (m_worker.joinable()) m_worker.join();

    m_running.store(true);
    m_stop.store(false);
    LOG_INFO << "启动最近记录采集线程";
    m_worker = std::thread(&RecentFetcher::workerRun, this);
}

void RecentFetcher::stop() {
    m_stop.store(true);
    if (m_worker.joinable()) m_worker.join();
    m_running.store(false);
}

void RecentFetcher::workerRun() {
    const int maxItems = limit();

    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    QVector<RecentEntry> files;
    QVector<RecentEntry> folders;

    // Windows 的 Recent 固定在 Roaming AppData；Qt 的 GenericDataLocation
    // 在部分环境会返回 Local AppData，因此直接用 %APPDATA% 环境变量。
    const QByteArray appData = qgetenv("APPDATA");
    const QString base = appData.isEmpty()
        ? QDir::homePath() + QLatin1String("/AppData/Roaming")
        : QString::fromLocal8Bit(appData.constData());
    const QString recentDir = base + QLatin1String("/Microsoft/Windows/Recent");
    // Windows 会把 Recent 里的快捷方式标记为隐藏，必须显式包含 Hidden
    const QFileInfoList links = QDir(recentDir).entryInfoList(
        QStringList(QLatin1String("*.lnk")),
        QDir::Files | QDir::Hidden | QDir::System,
        QDir::Time | QDir::Reversed);
    LOG_INFO << "最近记录目录=" << recentDir.toStdString()
             << " 快捷方式数=" << links.size();

    for (const QFileInfo& link : links) {
        if (m_stop.load()) break;
        const QString target = resolveShortcut(link.absoluteFilePath());
        if (target.isEmpty()) continue;
        if (QFileInfo(target).isDir()) {
            appendUnique(folders, target, maxItems);
        } else {
            appendUnique(files, target, maxItems);
            // 注册表 RecentDocs\Folder 存的是 Shell 项显示名且常已失效，
            // 因此把有效最近文件所在的目录一并作为「最近使用的文件夹」。
            appendUnique(folders, QFileInfo(target).absolutePath(), maxItems);
        }
    }
    collectFolderMru(folders, maxItems);

    ::CoUninitialize();

    LOG_INFO << "最近记录采集完成 files=" << files.size()
             << " folders=" << folders.size();

    if (!m_stop.load()) {
        QMetaObject::invokeMethod(this, [this, files, folders] {
            emit finished(files, folders);
        }, Qt::QueuedConnection);
    }
    m_running.store(false);
}
