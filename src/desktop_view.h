#pragma once

#include <QWidget>

#include "group_layout.h"
#include "group_model.h"
#include "group_registry.h"
#include "group_source.h"
#include "hot_search.h"
#include "background_image.h"
#include "recent_items.h"
#include "music_watcher.h"
#include "lyrics_fetcher.h"
#include "recent_registry_watcher.h"

#include <QHash>
#include <QPoint>
#include <QSet>
#include <QSize>
#include <QString>
#include <QVector>

class QMenu;
class QTimer;
class QFileSystemWatcher;
class QEvent;
class QPainter;
class QMouseEvent;
class QWheelEvent;
class QKeyEvent;
class QContextMenuEvent;
class QDropEvent;
class QDragEnterEvent;
class QQuickWidget;
class QmlGroupModel;
class DesktopIconProvider;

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
    ~DesktopView() override;

    void reload();
    // Shell 条目级变更的增量更新：只重建变化的桌面条目，保留其余虚拟条目。
    void applyShellChanges(const QStringList& paths);
    void setAutoStartChecked(bool checked);
    bool groupMode() const { return m_groupMode; }
    void setGroupMode(bool on);
    void refreshHotSearch();   // 手动/定时刷新热搜
    void refreshGroup(int gi); // 按分组来源触发对应的后台刷新

    // 交互式搜索与自定义分组（托盘与右键菜单共用入口）
    void startSearch();
    void clearSearch();
    void createCustomGroup();
    // 设置窗口改动配置后立即生效：重读开关、启停定时器/抓取、重建分组。
    void applySettings();
    // 壁纸设置窗口改动后立即生效（GIF 动态壁纸由桌面壳绘制）。
    void applyWallpaperBackground();

private slots:
    void onHotSearchFinished(const QVector<HotTopic>& topics);
    void onRecentFinished(const QVector<RecentEntry>& files,
                          const QVector<RecentEntry>& folders);
    void scheduleRecentFetch();   // 事件驱动触发的最近记录采集（带短防抖）
    void onMusicTick();
    void onLyricsReady(const LyricsData& data);
    void onLyricsTick();          // 歌词滚动刷新（只 update，不 reload）

signals:
    void exitRequested();
    void refreshRequested();
    void autoStartToggled(bool enable);

protected:
    bool event(QEvent* event) override;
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
    void requestDeferredSave();
    void setupQmlRenderer();
    void syncQmlSnapshot();
    void markQmlDirty();
    QString currentLyricText() const;
    void saveLayout() const;
    void saveGroupLayout() const;
    void saveGroupOverridesOnly() const;   // 跨组移动时只持久化归属，不重写全部图标坐标
    void applyFreeLayout();
    void buildGroups();
    void layoutGroups();
    void layoutGroups(const QSet<int>& groupIndices); // 只重排指定分组，避免整屏重算
    void applyRubberBandSelection();
    void drawItem(QPainter& p, int index);
    void drawGroup(QPainter& p, const desktop::Group& g);

    // 标题栏按钮商业图标贴图（替代手绘几何图形）
    enum ButtonIcon {
        IconFoldDown, IconFoldUp, IconImage, IconRefresh,
        IconPrev, IconPlay, IconPause, IconNext, IconPin, IconPinFill,
        IconCount
    };
    void loadButtonIcons();                                   // 从 exe 目录 icons/ 加载
    void drawButtonIcon(QPainter& p, const QRect& rect,
                        ButtonIcon icon, bool emphasized);     // 按矩形居中绘制并着色
    QPixmap m_buttonIcons[IconCount];
    void drawWallpaper(QPainter& p);       // 动态壁纸（GIF）帧绘制
    void saveGroupBackgrounds() const;
    void syncGroupBackgrounds();           // 按当前分组启停背景动图
    void chooseGroupBackground(int gi);
    void clearGroupBackground(int gi);
    void setBackgroundsPaused(bool paused); // 拖动/缩放期间冻结所有动图
    void renameGroup(int gi);                // 通用分组重命名（标题覆盖）

    // 音乐分组标题栏的媒体控制按钮：返回 1=上一首 2=播放暂停 3=下一首，0=未命中
    int  mediaButtonAt(const QPoint& pos, int* outGroup = nullptr) const;

    int  itemAt(const QPoint& pos) const;
    int  groupAt(const QPoint& pos) const;
    int  backgroundButtonAt(const QPoint& pos) const;  // 标题栏背景按钮命中分组索引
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

    LyricsFetcher    m_lyricsFetcher;          // 在线歌词抓取（后台线程 + 本地缓存）
    LyricsData       m_lyrics;                 // 当前曲目歌词
    QString          m_lyricsKey;              // 当前歌词对应的曲目 key
    QTimer*          m_lyricsTimer = nullptr;  // 歌词滚动刷新（250ms）
    qint64           m_lyricsStartMs = 0;      // 本曲目开始播放的时钟（毫秒）
    qint64           m_lyricsPausedAt = 0;     // 暂停时刻，用于续播
    qint64           m_lastMusicTickMs = 0;    // 上次检测时刻，用于把切歌起点回退半个间隔
    bool             m_lyricsPaused = false;

    QTimer*          m_recentTimer = nullptr;   // 最近记录轮询兜底（20s）
    QTimer*          m_recentEventTimer = nullptr; // 事件驱动触发的短防抖
    QFileSystemWatcher* m_recentDirWatcher = nullptr; // 监控 Recent 目录
    RecentRegistryWatcher m_recentRegistryWatcher;    // 监控注册表 MRU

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

    // Windows 式拖拽框选：空白处按住左键拖出半透明矩形
    bool         m_rubberBandActive = false;
    bool         m_rubberBandMoving = false;
    QPoint       m_rubberOrigin;
    QPoint       m_rubberCurrent;
    QVector<int> m_rubberBaseSelection;
    Qt::KeyboardModifiers m_rubberModifiers = Qt::NoModifier;

    bool    m_groupMode = false;

    // 按稳定 spec id 索引的持久化状态
    desktop::Overrides       m_overrides;       // path -> spec id
    QHash<QString, bool>     m_collapsed;       // spec id -> 折叠
    QHash<QString, bool>     m_groupPinned;     // spec id -> 固定
    QHash<QString, QPoint>   m_groupPositions;  // spec id -> 自定义位置
    QHash<QString, QSize>    m_groupSizes;      // spec id -> 自定义尺寸
    QHash<QString, int>      m_groupScrolls;    // spec id -> 滚动偏移
    QHash<QString, QString>  m_groupBackgroundPaths;  // spec id -> 背景图片/GIF 路径
    QHash<QString, QString>  m_groupTitles;     // spec id -> 用户自定义分组标题
    QHash<QString, BackgroundImage*> m_groupBackgrounds; // spec id -> 当前背景播放器
    bool                     m_backgroundsPaused = false; // 拖动/缩放期间的全局冻结
    BackgroundImage          m_wallpaperBackground;      // GIF 动态壁纸
    QTimer*                  m_wallpaperRepaintTimer = nullptr; // 壁纸帧重绘节流
    int                      m_wallpaperStyle = 0;       // 与 WallpaperManager 的 style 一致
    QString                  m_wallpaperPath;            // QML 壁纸源（与配置一致）

    // Qt Quick / Scene Graph 渲染层：QWidget 只保留交互与命中测试
    QQuickWidget*            m_qmlWidget = nullptr;
    QmlGroupModel*           m_qmlModel = nullptr;
    DesktopIconProvider*     m_iconProvider = nullptr;
    QTimer*                  m_qmlSyncTimer = nullptr;
    QTimer*                  m_saveTimer = nullptr;
    bool                     m_qmlWanted = true;
    bool                     m_qmlActive = false;
    bool                     m_profile = false;
    bool                     m_noBackgrounds = false;

    int                      m_dropGroup = -1;
};
