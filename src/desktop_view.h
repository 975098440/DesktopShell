#pragma once

#include <QWidget>

#include "group_layout.h"
#include "group_model.h"
#include "group_registry.h"
#include "group_source.h"
#include "hot_search.h"
#include "recent_items.h"
#include "music_watcher.h"

#include <QHash>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

class QMenu;
class QTimer;
class QEvent;
class QPainter;
class QMouseEvent;
class QWheelEvent;
class QKeyEvent;
class QContextMenuEvent;
class QDropEvent;
class QDragEnterEvent;

/**
 * 桌面图标视图（自绘）。
 *
 * 架构分层：
 *  - 数据模型：desktop::Item / Group / GroupSpec（无 UI 依赖）
 *  - 来源层：IGroupSource 的可插拔实现（分类、搜索、未来任意类型）
 *  - 注册表：GroupRegistry 聚合来源，统一处理归属与覆盖
 *  - 布局层：GroupLayout 纯算法排布分组与图标
 *  - 本类：仅负责视图绘制、鼠标交互、右键菜单、持久化
 *
 * 新增一种分组展示方式时，只需实现 IGroupSource 并注册，本类无需改动。
 */
class DesktopView : public QWidget {
    Q_OBJECT
public:
    explicit DesktopView(QWidget* parent = nullptr);

    void reload();
    void setAutoStartChecked(bool checked);
    bool groupMode() const { return m_groupMode; }
    void setGroupMode(bool on);
    void refreshHotSearch();   // 手动/定时刷新热搜
    void refreshGroup(int gi); // 按分组来源触发对应的后台刷新

    // 交互式搜索与自定义分组（托盘与右键菜单共用入口）
    void startSearch();
    void clearSearch();
    void createCustomGroup();

private slots:
    void onHotSearchFinished(const QVector<HotTopic>& topics);
    void onRecentFinished(const QVector<RecentEntry>& files,
                          const QVector<RecentEntry>& folders);
    void onMusicTick();

signals:
    void exitRequested();
    void refreshRequested();
    void autoStartToggled(bool enable);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct ResizeHit {
        int group = -1;
        int handle = GroupLayout::NoHandle;
    };
    ResizeHit resizeHitAt(const QPoint& pos) const;

    void loadSettings();
    void saveLayout() const;
    void saveGroupLayout() const;
    void applyFreeLayout();
    void buildGroups();
    void layoutGroups();
    void drawItem(QPainter& p, int index);
    void drawGroup(QPainter& p, const desktop::Group& g);

    int  itemAt(const QPoint& pos) const;
    int  groupAt(const QPoint& pos) const;
    int  groupHeaderAt(const QPoint& pos) const;
    int  owningGroup(int itemIndex) const;   // 条目当前归属的分组索引
    void toggleGroup(int gi);
    void togglePin(int gi);
    void renameCustomGroup(int gi);
    void deleteCustomGroup(int gi);
    void moveGroup(int gi, const QPoint& delta);
    void clearSelection();

    QString keyForPath(const QString& path) const;
    QString settingsFile() const;
    static bool copyRecursively(const QString& src, const QString& dst);

private:
    // 来源与注册表（分组类型的扩展点都集中在这里）
    CategoryGroupSource m_categorySource;
    SearchGroupSource   m_searchSource;
    InteractiveSearchSource m_querySource;  // 交互式搜索结果
    CustomGroupSource   m_customSource;     // 自定义分组（与分类同类）
    HotSearchGroupSource m_hotSource;
    RecentGroupSource   m_recentSource;
    MusicGroupSource    m_musicSource;
    GroupRegistry       m_registry;

    HotSearchFetcher m_hotFetcher;   // 多线程热搜抓取器
    QVector<HotTopic> m_hotTopics;   // 当前热搜缓存
    QTimer*          m_hotTimer = nullptr;
    bool             m_hotRefreshing = false;  // 刷新按钮的进行中状态

    RecentFetcher    m_recentFetcher;          // 工作线程采集最近记录
    QVector<RecentEntry> m_recentFiles;
    QVector<RecentEntry> m_recentFolders;

    MusicWatcher     m_musicWatcher;           // 正在播放检测
    NowPlaying       m_nowPlaying;
    QTimer*          m_musicTimer = nullptr;

    QTimer*          m_recentTimer = nullptr;   // 最近记录自动更新轮询

    QVector<desktop::Item>  m_items;
    QVector<int>            m_selected;
    QVector<desktop::Group> m_groups;

    QPoint  m_hoverPos{-1, -1};     // 用于按钮/条目的悬停高亮（自绘控件无 QSS hover）
    int     m_pressedIndex = -1;
    int     m_pressedHeader = -1;
    bool    m_movingGroup = false;
    QPoint  m_pressPos;

    // 分组缩放状态
    int     m_resizeGroup = -1;
    int     m_resizeHandle = GroupLayout::NoHandle;
    QRect   m_resizeStartRect;
    QPoint  m_resizeStartPos;
    QHash<int, QPoint> m_origins;   // 拖拽起始时各选中项的原始位置
    bool    m_moving = false;
    bool    m_autoStartChecked = false;
    QSize   m_lastSize;

    bool    m_groupMode = false;

    // 按稳定 spec id 索引的持久化状态
    desktop::Overrides       m_overrides;       // path -> spec id
    QHash<QString, bool>     m_collapsed;       // spec id -> 折叠
    QHash<QString, bool>     m_groupPinned;     // spec id -> 固定
    QHash<QString, QPoint>   m_groupPositions;  // spec id -> 自定义位置
    QHash<QString, QSize>    m_groupSizes;      // spec id -> 自定义尺寸
    QHash<QString, int>      m_groupScrolls;    // spec id -> 滚动偏移
    int                      m_dropGroup = -1;
};
