#include "desktop_window.h"

#include <windows.h>

#include "desktop_view.h"
#include "shell_utils.h"
#include "autostart.h"
#include "wallpaper_settings.h"
#include "group_settings.h"
#include "settings_dialog.h"
#include "logger_adapter.h"

#include <QVBoxLayout>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QApplication>
#include <QScreen>
#include <QShowEvent>
#include <QCloseEvent>
#include <QStyle>
#include <QFileInfo>
#include <QDateTime>
#include <QDebug>

DesktopWindow::DesktopWindow(QWidget* parent) : QWidget(parent) {
    // 无边框、不进任务栏；透明背景露出系统壁纸
    // 无边框 + 置底：普通顶层窗口天然位于壁纸之上、应用窗口之下。
    // 不用 Qt::Tool / SetParent 到 Progman——那样 Qt 不产生任何绘制。
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint |
                   Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setWindowTitle(QStringLiteral("桌面管理"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_view = new DesktopView(this);
    layout->addWidget(m_view);

    buildTray();
    setupWatcher();

    // 条目级通知：拿到具体变更的文件，交给视图做增量更新。
    connect(&m_dirWatcher, &DesktopDirWatcher::itemsChanged,
            this, &DesktopWindow::onShellItemsChanged);

    connect(m_view, &DesktopView::exitRequested, this, &DesktopWindow::quit);

    // 图标布局变更时同步自启状态到托盘菜单
    connect(m_view, &DesktopView::autoStartToggled, this, [this](bool enabled) {
        if (m_tray) {
            for (QAction* a : m_tray->contextMenu()->actions()) {
                if (a->text() == QStringLiteral("开机自启动")) {
                    a->setChecked(enabled);
                }
            }
        }
    });

    // 防抖刷新：文件变化很密集，等 400ms 再统一 reload
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(400);
    connect(m_refreshTimer, &QTimer::timeout, this, &DesktopWindow::refreshIcons);

    // 条目级通知在 250ms 内合并：一次"另存为"会产生 CREATE+UPDATE+RENAME 多个事件
    m_shellApplyTimer = new QTimer(this);
    m_shellApplyTimer->setSingleShot(true);
    m_shellApplyTimer->setInterval(250);
    connect(m_shellApplyTimer, &QTimer::timeout, this, &DesktopWindow::flushShellChanges);

    // 定时同步几何（多显示器/分辨率变化）
    m_geometryTimer = new QTimer(this);
    m_geometryTimer->setInterval(3000);
    connect(m_geometryTimer, &QTimer::timeout, this, &DesktopWindow::syncGeometry);
    m_geometryTimer->start();

    // explorer 重启导致原生图标重新出现时，也顺手刷新一次
    connect(NativeDesktop::instance(), &NativeDesktop::nativeIconsReappeared,
            this, &DesktopWindow::refreshIcons);

    syncGeometry();
    // 真正的 reload 放到 showEvent：那时布局已完成、视图已撑满
}

DesktopWindow::~DesktopWindow() {
    m_dirWatcher.stop();
    detachFromDesktop();
}

void DesktopWindow::applyTrayOnlyStyle() {
    // Qt 的窗口标志在 Windows 上仍可能保留 WS_EX_APPWINDOW，导致进任务栏。
    // 显式加 WS_EX_TOOLWINDOW / 去 WS_EX_APPWINDOW，让主窗口像 QQ/向日葵一样
    // 只在托盘显示；同时使用普通顶层窗口（不 SetParent），不影响自绘。
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex &= ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    // 只清 APPWINDOW 不够：可见且无 owner 的顶层窗口仍会进任务栏。
    // 必须再加 TOOLWINDOW，Windows 才会把它当作工具窗口不放任务栏。
    // 注意：不能在构造期调用 winId() 加这个样式，否则子视图不绘制；
    // 这里在 showEvent / 定时器里调用，实测不影响透明自绘。
    ex |= WS_EX_TOOLWINDOW;
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
}

void DesktopWindow::buildTray() {
    m_tray = new QSystemTrayIcon(this);
    m_tray->setIcon(style()->standardIcon(QStyle::SP_ComputerIcon));
    m_tray->setToolTip(QStringLiteral("桌面管理"));

    auto* menu = new QMenu(this);

    // 菜单标题：明确程序名称，用户可见的统一叫法
    QAction* title = menu->addAction(QStringLiteral("桌面管理"));
    title->setEnabled(false);
    menu->addSeparator();

    QAction* refresh = menu->addAction(QStringLiteral("刷新桌面"));
    connect(refresh, &QAction::triggered, this, &DesktopWindow::refreshIcons);

    QAction* settings = menu->addAction(QStringLiteral("设置..."));
    connect(settings, &QAction::triggered, this, [this] {
        SettingsDialog dlg(this);
        connect(&dlg, &SettingsDialog::applied, this,
                [this] { m_view->applySettings(); });
        connect(&dlg, &SettingsDialog::wallpaperApplied, this,
                [this] { m_view->applyWallpaperBackground(); });
        dlg.exec();
    });

    QAction* search = menu->addAction(QStringLiteral("搜索文件..."));
    connect(search, &QAction::triggered, this, [this] { m_view->startSearch(); });

    QAction* newGroup = menu->addAction(QStringLiteral("新建分组..."));
    connect(newGroup, &QAction::triggered, this,
            [this] { m_view->createCustomGroup(); });

    menu->addSeparator();

    QAction* autoStart = menu->addAction(QStringLiteral("开机自启动"));
    autoStart->setCheckable(true);
    autoStart->setChecked(AutoStart::isEnabled());
    connect(autoStart, &QAction::triggered, this,
            [this, autoStart](bool checked) {
        if (!AutoStart::setEnabled(checked)) {
            qWarning() << "[桌面管理] 设置开机自启失败";
        }
        const bool actual = AutoStart::isEnabled();
        autoStart->setChecked(actual);
        m_view->setAutoStartChecked(actual);
    });

    menu->addSeparator();

    QAction* quit = menu->addAction(QStringLiteral("退出桌面"));
    connect(quit, &QAction::triggered, this, &DesktopWindow::quit);

    m_tray->setContextMenu(menu);
    m_tray->show();
}

void DesktopWindow::setupWatcher() {
    m_watcher = new QFileSystemWatcher(this);
    const QStringList dirs = { ShellUtils::userDesktopDir(),
                               ShellUtils::publicDesktopDir() };
    for (const QString& d : dirs) {
        if (!d.isEmpty() && QFileInfo::exists(d)) m_watcher->addPath(d);
    }

    // 目录级信号作为兜底：Shell 条目通知漏掉的事件（例如某些 Explorer 操作）
    // 仍会由它触发全量 reload。但 Shell 通知已经处理过的变更会在 1 秒内抑制
    // 这里的全量刷新，避免一次操作触发两次重建。
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (QDateTime::currentMSecsSinceEpoch() - m_lastShellNotifyMs < 1000) return;
        m_refreshTimer->start();
    });
}

void DesktopWindow::setupDirWatcher() {
    m_dirWatcher.start({ ShellUtils::userDesktopDir(),
                         ShellUtils::publicDesktopDir() });
}

void DesktopWindow::onShellItemsChanged(const QStringList& paths) {
    m_lastShellNotifyMs = QDateTime::currentMSecsSinceEpoch();
    if (paths.isEmpty()) {
        m_refreshTimer->start();
        return;
    }
    for (const QString& p : paths) {
        if (!m_pendingShellPaths.contains(p, Qt::CaseInsensitive))
            m_pendingShellPaths.append(p);
    }
    m_shellApplyTimer->start();
}

void DesktopWindow::flushShellChanges() {
    if (m_pendingShellPaths.isEmpty()) return;
    LOG_INFO << "桌面条目增量更新 paths=" << m_pendingShellPaths.size();
    m_view->applyShellChanges(m_pendingShellPaths);
    m_pendingShellPaths.clear();
}

void DesktopWindow::refreshIcons() {
    m_view->reload();
}

void DesktopWindow::syncGeometry() {
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) return;

    const QRect g = screen->virtualGeometry();   // 覆盖所有显示器
    if (geometry() != g) {
        setGeometry(g);
    }
    // Qt 在 setGeometry / 多显示器切换后可能重建原生句柄，重新确认不进任务栏
    applyTrayOnlyStyle();
}

void DesktopWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    applyTrayOnlyStyle();
    setupDirWatcher();
    syncGeometry();
    // 此时布局才真正把 QListWidget 撑满，必须在这之后重新排版图标，
    // 否则构造函数里 reload() 时视图还是默认的 100x30，图标全被裁掉。
    layout()->activate();
    m_view->reload();
}

void DesktopWindow::closeEvent(QCloseEvent* event) {
    event->ignore();   // 不直接关闭，走统一退出流程恢复原生桌面
    quit();
}

void DesktopWindow::attachToDesktop() {
    NativeDesktop::instance()->attach(
        reinterpret_cast<HWND>(winId()));
}

void DesktopWindow::detachFromDesktop() {
    NativeDesktop::instance()->detach();
}

void DesktopWindow::quit() {
    detachFromDesktop();
    qApp->quit();
}
