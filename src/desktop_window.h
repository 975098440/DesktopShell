#pragma once

#include <QWidget>

#include "native_desktop.h"
#include "desktop_dir_watcher.h"

#include <QStringList>

class DesktopView;
class QSystemTrayIcon;
class QFileSystemWatcher;
class QTimer;

class DesktopWindow : public QWidget {
    Q_OBJECT
public:
    explicit DesktopWindow(QWidget* parent = nullptr);
    ~DesktopWindow() override;

    void attachToDesktop();
    void detachFromDesktop();

protected:
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private slots:
    void refreshIcons();
    void syncGeometry();
    void quit();
    void onShellItemsChanged(const QStringList& paths);
    void flushShellChanges();

private:
    void buildTray();
    void setupWatcher();
    void setupDirWatcher();
    void applyTrayOnlyStyle();

private:
    DesktopView*        m_view     = nullptr;
    QSystemTrayIcon*    m_tray     = nullptr;
    QFileSystemWatcher* m_watcher  = nullptr;
    QTimer*             m_refreshTimer = nullptr;
    QTimer*             m_geometryTimer = nullptr;
    DesktopDirWatcher   m_dirWatcher;
    QTimer*             m_shellApplyTimer = nullptr;  // 合并连续的条目级通知
    QStringList         m_pendingShellPaths;
    qint64              m_lastShellNotifyMs = 0;       // 抑制紧随其后的目录级兜底
};
