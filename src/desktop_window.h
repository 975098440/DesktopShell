#pragma once

#include <QWidget>

#include "native_desktop.h"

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

private:
    void buildTray();
    void setupWatcher();
    void applyTrayOnlyStyle();

private:
    DesktopView*        m_view     = nullptr;
    QSystemTrayIcon*    m_tray     = nullptr;
    QFileSystemWatcher* m_watcher  = nullptr;
    QTimer*             m_refreshTimer = nullptr;
    QTimer*             m_geometryTimer = nullptr;
};
