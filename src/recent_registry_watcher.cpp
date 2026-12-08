#include "recent_registry_watcher.h"

#include "logger_adapter.h"

namespace {
const wchar_t* kRecentDocsFolder =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\RecentDocs\\Folder";
} // namespace

RecentRegistryWatcher::RecentRegistryWatcher(QObject* parent) : QObject(parent) {}

RecentRegistryWatcher::~RecentRegistryWatcher() {
    stop();
}

void RecentRegistryWatcher::start() {
    if (m_running.exchange(true)) return;
    m_stop.store(false);
    m_thread = std::thread(&RecentRegistryWatcher::run, this);
}

void RecentRegistryWatcher::stop() {
    if (!m_running.load()) return;
    m_stop.store(true);
    if (m_thread.joinable()) m_thread.join();
    m_running.store(false);
}

void RecentRegistryWatcher::run() {
    HKEY key = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRecentDocsFolder, 0,
                        KEY_NOTIFY, &key) != ERROR_SUCCESS) {
        LOG_WARNING << "打开 RecentDocs\\Folder 注册表键失败，改用轮询兜底";
        m_running.store(false);
        return;
    }

    HANDLE hEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!hEvent) {
        ::RegCloseKey(key);
        m_running.store(false);
        return;
    }

    while (!m_stop.load()) {
        // 每次等待前都要重新注册：RegNotifyChangeKeyValue 是一次性的。
        const LONG ret = ::RegNotifyChangeKeyValue(
            key, TRUE,
            REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET,
            hEvent, TRUE);
        if (ret != ERROR_SUCCESS) {
            LOG_WARNING << "RegNotifyChangeKeyValue 失败 code=" << ret;
            break;
        }
        // 1 秒超时检查停止标志，保证退出时不会卡在无限等待上。
        if (::WaitForSingleObject(hEvent, 1000) == WAIT_OBJECT_0) {
            if (m_stop.load()) break;
            LOG_INFO << "检测到 RecentDocs\\Folder 变更";
            QMetaObject::invokeMethod(this, [this] { emit changed(); },
                                      Qt::QueuedConnection);
        }
    }

    ::CloseHandle(hEvent);
    ::RegCloseKey(key);
    m_running.store(false);
}
