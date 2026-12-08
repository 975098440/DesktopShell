#include "desktop_dir_watcher.h"

#include <QDir>
#include <QMetaObject>
#include <memory>
#include "logger_adapter.h"

DesktopDirWatcher::DesktopDirWatcher(QObject* parent) : QObject(parent) {}

DesktopDirWatcher::~DesktopDirWatcher() {
    stop();
}

void DesktopDirWatcher::start(const QStringList& dirs) {
    if (m_started.exchange(true)) return;

    for (const QString& dir : dirs) {
        if (dir.isEmpty() || !QDir(dir).exists()) continue;
        auto ctx = std::make_unique<WatchContext>();
        ctx->dir = dir;

        const std::wstring wide = dir.toStdWString();
        // 同步阻塞模式：工作线程直接阻塞在 ReadDirectoryChangesW 上，
        // 不用 OVERLAPPED/事件（在本机桌面目录上 OVERLAPPED 会同步返回空结果）。
        ctx->hDir = ::CreateFileW(
            wide.c_str(), FILE_LIST_DIRECTORY,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (ctx->hDir == INVALID_HANDLE_VALUE) {
            LOG_WARNING << "打开桌面目录失败 dir=" << dir.toStdString()
                        << " err=" << ::GetLastError();
            ctx->hDir = nullptr;
            continue;
        }
        ctx->thread = std::thread(&DesktopDirWatcher::watchThread, this, ctx.get());
        ctx->hThread = ctx->thread.native_handle();
        m_contexts.push_back(std::move(ctx));
    }

    if (!m_contexts.empty()) {
        LOG_INFO << "条目级目录监控已启动 目录数=" << m_contexts.size();
    }
}

void DesktopDirWatcher::stop() {
    if (!m_started.exchange(false)) return;

    for (auto& ctx : m_contexts) {
        ctx->stop.store(true);
        // 唤醒阻塞在同步 ReadDirectoryChangesW 上的工作线程
        if (ctx->hThread) ::CancelSynchronousIo(ctx->hThread);
        if (ctx->thread.joinable()) ctx->thread.join();
        if (ctx->hDir) ::CloseHandle(ctx->hDir);
    }
    m_contexts.clear();
}

void DesktopDirWatcher::watchThread(WatchContext* ctx) {
    QByteArray buffer(64 * 1024, Qt::Uninitialized);

    while (!ctx->stop.load()) {
        DWORD bytes = 0;
        BOOL ok = ::ReadDirectoryChangesW(
            ctx->hDir, buffer.data(), static_cast<DWORD>(buffer.size()), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES,
            &bytes, nullptr, nullptr);

        if (!ok) {
            if (!ctx->stop.load())
                LOG_WARNING << "ReadDirectoryChangesW 失败 err=" << ::GetLastError();
            break;
        }
        if (ctx->stop.load()) break;

        if (bytes > 0) {
            const QStringList changes = parseNotifications(ctx->dir, buffer, bytes);
            if (!changes.isEmpty()) {
                LOG_INFO << "桌面目录条目变更 目录=" << ctx->dir.toStdString()
                         << " 条目数=" << changes.size();
                QMetaObject::invokeMethod(
                    this, [this, changes] { emit itemsChanged(changes); },
                    Qt::QueuedConnection);
            }
        }
    }
}

QStringList DesktopDirWatcher::parseNotifications(
    const QString& dir, const QByteArray& buffer, DWORD bytes) {
    QStringList out;
    auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(const_cast<char*>(buffer.constData()));
    DWORD consumed = 0;
    while (info && consumed < bytes) {
        const int len = static_cast<int>(info->FileNameLength / sizeof(wchar_t));
        if (len > 0) {
            const QString name = QString::fromWCharArray(info->FileName, len);
            if (name.compare(QLatin1String("desktop.ini"), Qt::CaseInsensitive) != 0) {
                out.append(QDir(dir).filePath(name));
            }
        }
        if (info->NextEntryOffset == 0) break;
        consumed += info->NextEntryOffset;
        info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(
            reinterpret_cast<char*>(info) + info->NextEntryOffset);
    }
    out.removeDuplicates();
    return out;
}
