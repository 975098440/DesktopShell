#include "desktop_view.h"
#include "visual_theme.h"

#include "shell_utils.h"
#include "autostart.h"
#include "group_settings.h"
#include "wallpaper_settings.h"
#include "settings_dialog.h"
#include "media_controller.h"
#include "qml_group_model.h"

#include <QFileDialog>
#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QBrush>
#include <QEvent>
#include <QPolygon>
#include <QPolygonF>
#include <QFontMetrics>
#include <QTextOption>
#include <QMenu>
#include <QAction>
#include <QInputDialog>
#include <QMessageBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QSet>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include <QSettings>
#include <QDateTime>
#include <QFileIconProvider>
#include <QFileSystemWatcher>
#include <QCryptographicHash>
#include <QApplication>
#include <QDebug>
#include <QTimer>
#include <QDesktopServices>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickWidget>
#include <QVBoxLayout>
#include <cmath>
#include "logger_adapter.h"

using namespace desktop;

namespace {

// 给主题色替换透明度：绘制玻璃高光、徽章底色时统一使用。
inline QColor alphaOf(const QColor& c, int a) { return ui::alpha(c, a); }

// 商业软件式投影：两层低透明度扩散 + 一层贴边暗部，比多层同心框更干净，
// 也适用于透明分层窗口（QGraphicsDropShadowEffect 在分层窗口上不生效）。
void drawCardShadow(QPainter& p, const QRect& r, int radius) {
    p.setPen(Qt::NoPen);
    p.setBrush(ui::shadowOuter());
    p.drawRoundedRect(r.adjusted(-9, -9, 9, 9), radius + 9, radius + 9);
    p.setBrush(ui::shadowInner());
    p.drawRoundedRect(r.adjusted(-3, -3, 3, 3), radius + 3, radius + 3);
}

} // namespace

DesktopView::DesktopView(QWidget* parent) : QWidget(parent) {
    setObjectName(QLatin1String("desktopView"));
    setAcceptDrops(true);
    setMouseTracking(true);   // 关注边缘光标反馈，提示可拖拽调整大小
    setAutoFillBackground(false);
    m_autoStartChecked = AutoStart::isEnabled();

    loadButtonIcons();   // 标题栏按钮图标贴图

    // 商业级渲染路线：Qt Quick Scene Graph + RHI(D3D11) 负责所有视觉合成。
    // QWidget 退化为输入层与数据源，只在 DESKTOP_SHELL_RENDERER=qpainter 时
    // 退回旧的 QPainter 路径，便于诊断。
    m_qmlWanted = qgetenv("DESKTOP_SHELL_RENDERER") != "qpainter";
    m_profile = !qgetenv("DESKTOP_SHELL_PROFILE").isEmpty();
    m_noBackgrounds = !qgetenv("DESKTOP_SHELL_NO_BACKGROUNDS").isEmpty();
    setupQmlRenderer();

    // 注册分组来源：新增来源只需在这里 addSource()，视图其余部分零改动。
    // 顺序即优先级：一个条目只归属第一个命中它的来源。
    // 热搜、搜索这类"虚拟视图"应排在分类之前，才能把条目从分类中抽取出来；
    // 未启用时它们不产生任何分组，因此不影响默认行为。
    m_registry.addSource(&m_querySource);
    m_registry.addSource(&m_hotSource);
    m_registry.addSource(&m_recentSource);
    m_registry.addSource(&m_musicSource);
    m_registry.addSource(&m_searchSource);
    m_registry.addSource(&m_customSource);
    m_registry.addSource(&m_categorySource);

    loadSettings();

    // 壁纸：静态图与 GIF 都由桌面壳在本窗口内自绘，Windows 系统壁纸不受影响。
    // 全屏重绘较贵，用单次定时器把帧通知压到最多 ~12fps。
    m_wallpaperRepaintTimer = new QTimer(this);
    m_wallpaperRepaintTimer->setSingleShot(true);
    m_wallpaperRepaintTimer->setInterval(80);
    connect(m_wallpaperRepaintTimer, &QTimer::timeout,
            this, [this] { update(); });
    connect(&m_wallpaperBackground, &BackgroundImage::changed,
            this, [this] {
                if (!m_wallpaperRepaintTimer->isActive())
                    m_wallpaperRepaintTimer->start();
            });
    applyWallpaperBackground();

    // 各来源的定时器 / 监控对象只创建、连接一次；启停统一交给 applySettings()。
    // 这样设置窗口把某个来源从"关"切成"开"时，无需重建连接也能立即工作。

    // 热搜
    connect(&m_hotFetcher, &HotSearchFetcher::finished,
            this, &DesktopView::onHotSearchFinished);
    m_hotTimer = new QTimer(this);
    // 必须在这里设 interval：applySettings() 里用 if(!m_hotTimer) 保护，
    // 定时器已在构造时创建，那里的 setInterval 永远不会执行。
    // QTimer 默认 interval=0，start() 后会随事件循环疯狂触发，吃满一核。
    m_hotTimer->setInterval(HotSearchFetcher::refreshMinutes() * 60 * 1000);
    connect(m_hotTimer, &QTimer::timeout, this, &DesktopView::refreshHotSearch);

    // 最近文件 / 文件夹：事件驱动为主（Recent 目录 + 注册表 MRU），20s 轮询兜底
    connect(&m_recentFetcher, &RecentFetcher::finished,
            this, &DesktopView::onRecentFinished);
    m_recentEventTimer = new QTimer(this);
    m_recentEventTimer->setSingleShot(true);
    m_recentEventTimer->setInterval(350);
    connect(m_recentEventTimer, &QTimer::timeout, this,
            &DesktopView::scheduleRecentFetch);

    m_recentDirWatcher = new QFileSystemWatcher(this);
    const QByteArray appData = qgetenv("APPDATA");
    const QString base = appData.isEmpty()
        ? QDir::homePath() + QLatin1String("/AppData/Roaming")
        : QString::fromLocal8Bit(appData.constData());
    const QString recentDir = base + QLatin1String("/Microsoft/Windows/Recent");
    if (QFileInfo::exists(recentDir)) m_recentDirWatcher->addPath(recentDir);
    connect(m_recentDirWatcher, &QFileSystemWatcher::directoryChanged, this,
            [this] {
                if (!GroupSettings::recentEnabled()) return;
                m_recentEventTimer->start();
            });
    connect(&m_recentRegistryWatcher, &RecentRegistryWatcher::changed,
            this, [this] {
                if (!GroupSettings::recentEnabled()) return;
                m_recentEventTimer->start();
            });

    m_recentTimer = new QTimer(this);
    m_recentTimer->setInterval(20000);
    connect(m_recentTimer, &QTimer::timeout, this, [this] {
        if (GroupSettings::recentEnabled()) m_recentFetcher.fetch();
    });

    // 正在播放
    m_musicTimer = new QTimer(this);
    // 同上：默认 interval=0 会让 onMusicTick 变成疯狂定时器，吃满一核。
    m_musicTimer->setInterval(MusicWatcher::intervalMs());
    connect(m_musicTimer, &QTimer::timeout, this, &DesktopView::onMusicTick);

    // 歌词滚动定时器：250ms 只重绘音乐分组区域，不触发 reload
    m_lyricsTimer = new QTimer(this);
    m_lyricsTimer->setInterval(250);
    connect(m_lyricsTimer, &QTimer::timeout, this, &DesktopView::onLyricsTick);
    connect(&m_lyricsFetcher, &LyricsFetcher::lyricsReady,
            this, &DesktopView::onLyricsReady);

    // 持久化合并：拖动/缩放/跨组移动时不要同步 QSettings::sync() 阻塞 UI 线程。
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(800);
    connect(m_saveTimer, &QTimer::timeout, this, [this] {
        saveLayout();
        saveGroupLayout();
        saveGroupOverridesOnly();
    });

    // 按配置启动各来源
    applySettings();
}

DesktopView::~DesktopView() {
    // 退出时把合并中的布局写入落盘，避免最后一次拖动丢失。
    if (m_saveTimer && m_saveTimer->isActive()) {
        saveLayout();
        saveGroupLayout();
        saveGroupOverridesOnly();
    }
    m_recentRegistryWatcher.stop();
}

// ---------------------------------------------------------------- QML/RHI 渲染层
void DesktopView::setupQmlRenderer() {
    if (!m_qmlWanted) return;

    m_iconProvider = new DesktopIconProvider;
    static const char* iconKeys[IconCount] = {
        "btn_fold_down", "btn_fold_up", "btn_image", "btn_refresh",
        "btn_prev", "btn_play", "btn_pause", "btn_next",
        "btn_pin", "btn_pin_fill"
    };
    for (int i = 0; i < IconCount; ++i) {
        m_iconProvider->setPixmap(QLatin1String(iconKeys[i]), m_buttonIcons[i]);
    }

    m_qmlModel = new QmlGroupModel(m_iconProvider, this);

    m_qmlWidget = new QQuickWidget(this);
    m_qmlWidget->setObjectName(QLatin1String("qmlRenderer"));
    m_qmlWidget->setResizeMode(QQuickWidget::SizeRootObjectToView);
    m_qmlWidget->setClearColor(Qt::transparent);
    m_qmlWidget->setAttribute(Qt::WA_NoSystemBackground, true);
    m_qmlWidget->setAttribute(Qt::WA_TranslucentBackground, true);
    // 输入继续由 DesktopView 这个 QWidget 处理，QML 只负责画。
    m_qmlWidget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_qmlWidget->setFocusPolicy(Qt::NoFocus);

    m_qmlWidget->engine()->addImageProvider(
        QStringLiteral("desktopicon"), m_iconProvider);
    m_qmlWidget->rootContext()->setContextProperty(
        QStringLiteral("shell"), m_qmlModel);
    m_qmlWidget->setSource(QUrl(QStringLiteral("qrc:/DesktopView.qml")));

    auto applyQmlStatus = [this](QQuickWidget::Status status) {
        if (status == QQuickWidget::Ready) {
            m_qmlActive = true;
            LOG_INFO << "QML/RHI 渲染层已就绪";
            markQmlDirty();
        } else if (status == QQuickWidget::Error) {
            // QML 加载失败时自动退回稳定的 QPainter 路径，不能让用户看到空桌面。
            m_qmlActive = false;
            if (m_qmlWidget) {
                for (const QQmlError& e : m_qmlWidget->errors()) {
                    LOG_ERROR << "QML 错误：" << e.toString().toStdString()
                              << " line=" << e.line();
                }
                m_qmlWidget->hide();
            }
            LOG_WARNING << "QML 渲染层加载失败，已退回 QPainter";
            applyWallpaperBackground();
            syncGroupBackgrounds();
            update();
        }
    };
    connect(m_qmlWidget, &QQuickWidget::statusChanged,
            this, applyQmlStatus);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_qmlWidget);

    // 鼠标移动、歌词滚动等高频小变化合并到一次快照，避免每帧重置模型。
    m_qmlSyncTimer = new QTimer(this);
    m_qmlSyncTimer->setSingleShot(true);
    m_qmlSyncTimer->setInterval(60);
    connect(m_qmlSyncTimer, &QTimer::timeout,
            this, &DesktopView::syncQmlSnapshot);

    // 从 qrc 加载时状态可能已同步变为 Ready，connect 之后补判一次。
    applyQmlStatus(m_qmlWidget->status());
}

void DesktopView::markQmlDirty() {
    if (!m_qmlActive || !m_qmlSyncTimer) return;
    if (!m_qmlSyncTimer->isActive()) m_qmlSyncTimer->start();
}

bool DesktopView::event(QEvent* event) {
    QElapsedTimer timer;
    if (m_profile) timer.start();

    const bool handled = QWidget::event(event);

    if (m_profile) {
        const qint64 elapsed = timer.elapsed();
        const int type = static_cast<int>(event->type());
        if ((type == QEvent::MouseMove || type == QEvent::Wheel ||
             type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease)
            && elapsed >= 4) {
            LOG_INFO << "UI事件耗时 type=" << type << " ms=" << elapsed;
        }
    }

    if (m_qmlActive) {
        switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::HoverMove:
        case QEvent::DragMove:
        case QEvent::Drop:
        case QEvent::KeyPress:
        case QEvent::Resize:
            markQmlDirty();
            break;
        default:
            break;
        }
    }
    return handled;
}

QString DesktopView::currentLyricText() const {
    if (!m_lyrics.valid()) return QString();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = m_lyricsPaused
        ? m_lyricsPausedAt - m_lyricsStartMs
        : nowMs - m_lyricsStartMs;
    int cur = -1;
    for (int i = 0; i < m_lyrics.lines.size(); ++i) {
        if (m_lyrics.lines[i].timeMs <= elapsed) cur = i;
        else break;
    }
    return cur >= 0 ? m_lyrics.lines[cur].text : QString();
}

void DesktopView::syncQmlSnapshot() {
    if (!m_qmlActive || !m_qmlModel) return;

    QElapsedTimer timer;
    if (m_profile) timer.start();

    QVector<QmlGroupModel::GroupSnapshot> snapshots;
    snapshots.reserve(m_groups.size());

    const QString lyric = currentLyricText();
    for (int gi = 0; gi < m_groups.size(); ++gi) {
        const desktop::Group& g = m_groups[gi];
        QmlGroupModel::GroupSnapshot s;
        s.id = g.spec.id;
        s.title = g.spec.title;
        s.rect = g.rect;
        s.titleRect = g.titleRect;
        s.color = g.spec.color;
        s.collapsed = g.collapsed;
        s.pinned = g.pinned;
        s.refreshable = g.refreshable;
        s.numbered = g.numbered;
        s.mediaPlaying = m_nowPlaying.playing;
        s.dropTarget = (m_dropGroup == gi);
        s.radius = kGroupRadius;
        s.backgroundPath = m_noBackgrounds ? QString()
                                           : m_groupBackgroundPaths.value(g.spec.id);
        s.headerHeight = kGroupTitleH;
        s.scroll = g.scroll;
        s.contentHeight = g.contentHeight;
        s.viewHeight = g.viewHeight;
        s.foldRect = GroupLayout::foldButtonRect(g);
        s.backgroundRect = GroupLayout::backgroundButtonRect(g);
        s.pinRect = GroupLayout::pinButtonRect(g);
        s.refreshRect = GroupLayout::refreshButtonRect(g);
        const bool isMusic = (g.spec.sourceId == m_musicSource.id());
        for (int b = 0; b < 3 && isMusic; ++b)
            s.mediaRects.append(GroupLayout::mediaButtonRect(g, b));

        s.items.reserve(g.items.size());
        for (int idx : g.items) {
            if (idx < 0 || idx >= m_items.size()) continue;
            const desktop::Item& it = m_items[idx];
            QmlGroupModel::ItemSnapshot item;
            item.index = idx;
            item.name = it.name;
            item.rect = it.rect;
            item.rank = it.rank;
            item.hotText = it.hotText;
            item.selected = m_selected.contains(idx);
            item.hovered = it.rect.contains(m_hoverPos);
            if (!it.pixmap.isNull()) {
                item.iconKey = QString::number(idx);
                m_iconProvider->setPixmap(item.iconKey, it.pixmap);
            }
            if (isMusic && it.path == MusicGroupSource::itemPath())
                item.lyric = lyric;
            s.items.append(item);
        }
        snapshots.append(s);
    }

    m_qmlModel->setWallpaperPath(m_noBackgrounds ? QString() : m_wallpaperPath);
    m_qmlModel->setWallpaperStyle(m_wallpaperStyle);
    m_qmlModel->setPaused(m_backgroundsPaused);
    m_qmlModel->setDraggingGroup(m_movingGroup || m_resizeGroup >= 0);
    const QRect band = QRect(m_rubberOrigin, m_rubberCurrent).normalized();
    m_qmlModel->setRubberBand(band);
    m_qmlModel->setRubberBandVisible(m_rubberBandActive && m_rubberBandMoving);
    m_qmlModel->setGroupsFromSnapshots(snapshots);

    if (m_profile && timer.elapsed() >= 2) {
        LOG_INFO << "QML快照耗时 groups=" << snapshots.size()
                 << " ms=" << timer.elapsed();
    }
}

// ---------------------------------------------------------------- 按钮图标贴图
void DesktopView::loadButtonIcons() {
    static const char* names[IconCount] = {
        "fold_down", "fold_up", "image", "refresh",
        "prev", "play", "pause", "next", "pin", "pin_fill"
    };
    const QString dir = QCoreApplication::applicationDirPath()
                      + QLatin1String("/icons/");
    for (int i = 0; i < IconCount; ++i) {
        m_buttonIcons[i].load(dir + QLatin1String(names[i]) + QLatin1String(".png"));
    }
}

void DesktopView::drawButtonIcon(QPainter& p, const QRect& rect,
                                 ButtonIcon icon, bool emphasized) {
    if (icon < 0 || icon >= IconCount || m_buttonIcons[icon].isNull()) return;
    // 图标为白色线性图形：用 opacity 表达 hover/选中态，与文字色系一致。
    const QPixmap& pm = m_buttonIcons[icon];
    const int size = qMin(rect.width(), rect.height());
    QRect target(rect.center().x() - size / 2,
                 rect.center().y() - size / 2, size, size);
    p.save();
    p.setOpacity(emphasized ? 1.0 : 0.62);
    p.drawPixmap(target, pm);
    p.restore();
}

// ---------------------------------------------------------------- 持久化
QString DesktopView::settingsFile() const {
    return QCoreApplication::applicationDirPath()
         + QLatin1String("/desktop_layout.ini");
}

QString DesktopView::keyForPath(const QString& path) const {
    const QByteArray hash = QCryptographicHash::hash(
        path.toUtf8(), QCryptographicHash::Md5);
    return QString::fromLatin1(hash.toHex());
}

void DesktopView::requestDeferredSave() {
    if (m_saveTimer) m_saveTimer->start();
}

void DesktopView::loadSettings() {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    m_groupMode = settings.value(QLatin1String("groupMode"), true).toBool();

    // QSettings 写 INI 时会把 spec id 里的 '/' 转义成 '\'，读回来时必须归一化，
    // 否则 category\6\x 会被当成一整个 key，位置/尺寸/折叠状态全部读不到。
    auto normalizeSpecId = [](QString s) {
        s.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return s;
    };

    // 用户覆盖：兼容旧值（纯数字分类索引）-> "category/N"
    settings.beginGroup(QLatin1String("groupOverrides"));
    const QStringList keys = settings.allKeys();
    for (const QString& k : keys) {
        const QString specId = GroupRegistry::migrateLegacySpecId(
            normalizeSpecId(settings.value(k).toString()));
        if (!specId.isEmpty()) m_overrides.insert(k, specId);
    }
    settings.endGroup();

    // 折叠状态：旧 key 为分类索引，迁移为 "category/N"
    settings.beginGroup(QLatin1String("groupCollapsed"));
    const QStringList ckeys = settings.allKeys();
    for (const QString& k : ckeys) {
        m_collapsed.insert(GroupRegistry::migrateLegacySpecId(normalizeSpecId(k)),
                           settings.value(k).toBool());
    }
    settings.endGroup();

    // 位置与固定状态：旧 key 为分类索引，迁移为 "category/N"
    settings.beginGroup(QLatin1String("groupLayout"));
    for (const QString& rawKey : settings.allKeys()) {
        const QString k = normalizeSpecId(rawKey);
        // spec id 本身含 '/'（如 "category/6"），因此最后一个 '/' 之后才是属性名，
        // 之前的部分整体是 spec id。不能用 section('/',0,0)/section('/',1)。
        const int slash = k.lastIndexOf(QLatin1Char('/'));
        const QString specPart = slash >= 0 ? k.left(slash) : k;
        const QString tail = slash >= 0 ? k.mid(slash + 1) : QString();
        const QString migrated = GroupRegistry::migrateLegacySpecId(specPart);
        if (migrated.isEmpty()) continue;
        if (tail == QLatin1String("pinned")) {
            m_groupPinned.insert(migrated, settings.value(rawKey).toBool());
        } else if (tail == QLatin1String("x") || tail == QLatin1String("y")) {
            QPoint& p = m_groupPositions[migrated];
            if (tail == QLatin1String("x")) p.setX(settings.value(rawKey).toInt());
            else p.setY(settings.value(rawKey).toInt());
        } else if (tail == QLatin1String("w") || tail == QLatin1String("h")) {
            QSize& s = m_groupSizes[migrated];
            if (tail == QLatin1String("w")) s.setWidth(settings.value(rawKey).toInt());
            else s.setHeight(settings.value(rawKey).toInt());
        } else if (tail == QLatin1String("scroll")) {
            m_groupScrolls.insert(migrated, settings.value(rawKey).toInt());
        }
    }
    settings.endGroup();

    // 分组背景：key 是稳定 spec id（含 '/'）。QSettings 读 INI 时会把分隔符
    // 还原成 '\' 或保留 '/'，统一归一化为 '/' 才能和 GroupSpec::id 对上。
    settings.beginGroup(QLatin1String("groupBackgrounds"));
    const QStringList bgKeys = settings.allKeys();
    for (const QString& k : bgKeys) {
        const QString path = settings.value(k).toString();
        if (path.isEmpty()) continue;
        QString id = k;
        id.replace(QLatin1Char('\\'), QLatin1Char('/'));
        m_groupBackgroundPaths.insert(id, path);
    }
    settings.endGroup();

    // 分组标题覆盖：任意分组都能重命名，key 同样是稳定 spec id。
    settings.beginGroup(QLatin1String("groupTitles"));
    for (const QString& k : settings.allKeys()) {
        const QString title = settings.value(k).toString();
        if (title.isEmpty()) continue;
        QString id = k;
        id.replace(QLatin1Char('\\'), QLatin1Char('/'));
        m_groupTitles.insert(id, title);
    }
    settings.endGroup();
}

void DesktopView::setAutoStartChecked(bool checked) {
    m_autoStartChecked = checked;
}

void DesktopView::setGroupMode(bool on) {
    if (m_groupMode == on) return;
    m_groupMode = on;
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.setValue(QLatin1String("groupMode"), on);
    settings.sync();
    m_selected.clear();
    m_pressedIndex = -1;
    if (m_groupMode) buildGroups();
    else applyFreeLayout();
    update();
    markQmlDirty();
}

void DesktopView::applySettings() {
    LOG_INFO << "应用分组设置变更";

    // ---- 热搜：总开关切换时启停定时器与抓取；关闭时清掉内存中的热搜条目 ----
    const bool hotOn = GroupSettings::hotSearchEnabled();
    if (hotOn) {
        m_hotTopics = m_hotFetcher.loadCache();
        if (!m_hotTimer) {
            m_hotTimer = new QTimer(this);
            m_hotTimer->setInterval(HotSearchFetcher::refreshMinutes() * 60 * 1000);
            connect(m_hotTimer, &QTimer::timeout, this, &DesktopView::refreshHotSearch);
        }
        m_hotTimer->setInterval(HotSearchFetcher::refreshMinutes() * 60 * 1000);
        m_hotTimer->start();
        QTimer::singleShot(800, this, &DesktopView::refreshHotSearch);
    } else {
        if (m_hotTimer) m_hotTimer->stop();
        m_hotFetcher.stop();
        m_hotTopics.clear();
        m_hotRefreshing = false;
    }

    // ---- 最近记录：总开关控制采集器与监控 ----
    const bool recentOn = GroupSettings::recentEnabled();
    if (recentOn) {
        if (!m_recentEventTimer) {
            m_recentEventTimer = new QTimer(this);
            m_recentEventTimer->setSingleShot(true);
            m_recentEventTimer->setInterval(350);
            connect(m_recentEventTimer, &QTimer::timeout, this,
                    &DesktopView::scheduleRecentFetch);
        }
        if (!m_recentTimer) {
            m_recentTimer = new QTimer(this);
            m_recentTimer->setInterval(20000);
            connect(m_recentTimer, &QTimer::timeout, this, [this] {
                m_recentFetcher.fetch();
            });
        }
        m_recentTimer->start();
        QTimer::singleShot(900, this, [this] { m_recentFetcher.fetch(); });
    } else {
        if (m_recentTimer) m_recentTimer->stop();
        if (m_recentEventTimer) m_recentEventTimer->stop();
        m_recentRegistryWatcher.stop();
        m_recentFiles.clear();
        m_recentFolders.clear();
    }

    // ---- 音乐 ----
    const bool musicOn = GroupSettings::musicEnabled();
    if (musicOn) {
        if (!m_musicTimer) {
            m_musicTimer = new QTimer(this);
            connect(m_musicTimer, &QTimer::timeout, this, &DesktopView::onMusicTick);
        }
        m_musicTimer->setInterval(MusicWatcher::intervalMs());
        m_musicTimer->start();
        QTimer::singleShot(600, this, &DesktopView::onMusicTick);
        if (m_lyricsTimer) m_lyricsTimer->start();
    } else {
        if (m_musicTimer) m_musicTimer->stop();
        if (m_lyricsTimer) m_lyricsTimer->stop();
        m_nowPlaying = NowPlaying();
        m_lyrics = LyricsData();
    }

    reload();
}

void DesktopView::refreshHotSearch() {
    if (!HotSearchFetcher::isEnabled()) return;
    LOG_INFO << "请求刷新热搜";
    m_hotRefreshing = true;
    update();
    m_hotFetcher.fetch();
}

void DesktopView::onHotSearchFinished(const QVector<HotTopic>& topics) {
    m_hotRefreshing = false;
    update();
    if (topics.isEmpty()) {
        LOG_WARNING << "本轮未获取到热搜数据，保留上次结果";
        return;
    }
    m_hotTopics = topics;
    m_hotFetcher.saveCache(m_hotTopics);
    LOG_INFO << "热搜结果已更新 条数=" << m_hotTopics.size();

    // 复用 reload 的装配逻辑，避免重复注入代码
    reload();
}

namespace {
QStringList recentPaths(const QVector<RecentEntry>& entries) {
    QStringList out;
    out.reserve(entries.size());
    for (const RecentEntry& e : entries) out << e.path;
    return out;
}
} // namespace

void DesktopView::onRecentFinished(const QVector<RecentEntry>& files,
                                   const QVector<RecentEntry>& folders) {
    // 轮询结果多数时候不变；只有真正变动才重建 UI，避免无谓闪烁。
    const bool changed = recentPaths(files) != recentPaths(m_recentFiles)
                      || recentPaths(folders) != recentPaths(m_recentFolders);
    m_recentFiles = files;
    m_recentFolders = folders;
    if (!changed) return;

    LOG_INFO << "最近记录已更新 files=" << files.size()
             << " folders=" << folders.size();
    reload();
}

void DesktopView::scheduleRecentFetch() {
    m_recentFetcher.fetch();
}

void DesktopView::onMusicTick() {
    if (!MusicWatcher::isEnabled()) return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const NowPlaying now = m_musicWatcher.poll();
    const bool playing = MusicWatcher::isPlaying();
    const bool trackChanged = now.title != m_nowPlaying.title
                           || now.hwnd != m_nowPlaying.hwnd;
    const bool playStateChanged = playing != m_nowPlaying.playing;

    // 切歌：重置歌词计时并抓取新歌词
    if (trackChanged) {
        m_nowPlaying = now;
        m_nowPlaying.playing = playing;
        m_lyricsPaused = !playing;
        m_lyricsPausedAt = 0;
        // 切歌实际发生在"上次检测"到"这次检测"之间，起点取这段的中点，
        // 否则歌词会系统性晚半个检测间隔。首次检测没有上次时刻，退回当前。
        if (m_lastMusicTickMs > 0) {
            m_lyricsStartMs = m_lastMusicTickMs + (nowMs - m_lastMusicTickMs) / 2;
        } else {
            m_lyricsStartMs = nowMs;
        }
        m_lyricsKey = now.title;
        m_lyrics = LyricsData();
        if (now.valid()) {
            LOG_INFO << "检测到正在播放 title=" << now.title.toStdString()
                     << " player=" << now.player.toStdString();
            // 先读缓存立即显示，再异步抓取更新
            m_lyrics = m_lyricsFetcher.loadCache(now.title);
            m_lyricsFetcher.fetch(now.title);
        } else {
            LOG_INFO << "未检测到播放器窗口";
        }
        reload();
    } else if (playStateChanged) {
        // 播放/暂停切换：累计已经播放的时间
        if (playing) {
            if (m_lyricsPausedAt > 0)
                m_lyricsStartMs += nowMs - m_lyricsPausedAt;
            m_lyricsPaused = false;
        } else {
            m_lyricsPausedAt = nowMs;
            m_lyricsPaused = true;
        }
        m_nowPlaying.playing = playing;
        update();
    }
    m_lastMusicTickMs = nowMs;
}

void DesktopView::onLyricsReady(const LyricsData& result) {
    if (result.title != m_lyricsKey || !result.valid()) return;
    m_lyrics = result;
    update();
    markQmlDirty();
}

void DesktopView::onLyricsTick() {
    if (!m_lyrics.valid() || m_lyricsPaused) return;
    markQmlDirty();
    // 只重绘音乐分组区域（若有），避免整屏刷新带动 GIF
    for (const desktop::Group& g : m_groups) {
        if (g.spec.sourceId == m_musicSource.id() && !g.rect.isEmpty()) {
            update(g.rect.adjusted(-2, -2, 2, 2));
            return;
        }
    }
}

void DesktopView::refreshGroup(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const QString sourceId = m_groups[gi].spec.sourceId;
    if (sourceId == m_hotSource.id()) {
        refreshHotSearch();
    } else if (sourceId == m_recentSource.id()) {
        LOG_INFO << "请求刷新最近记录";
        m_recentFetcher.fetch();
    } else if (sourceId == m_musicSource.id()) {
        onMusicTick();
    }
}

// ---------------------------------------------------------------- 搜索与自定义分组
void DesktopView::startSearch() {
    bool ok = false;
    const QString input = QInputDialog::getText(
        this, QStringLiteral("搜索文件"),
        QStringLiteral("输入文件名关键词（留空则清除搜索）："),
        QLineEdit::Normal, m_querySource.keyword(), &ok);
    if (!ok) return;

    const QString keyword = input.trimmed();
    if (keyword == m_querySource.keyword().trimmed()) return;
    m_querySource.setKeyword(keyword);
    LOG_INFO << "设置搜索关键词 keyword=" << keyword.toStdString();
    reload();
}

void DesktopView::clearSearch() {
    if (m_querySource.keyword().isEmpty()) return;
    m_querySource.setKeyword(QString());
    LOG_INFO << "清除搜索关键词";
    reload();
}

void DesktopView::createCustomGroup() {
    bool ok = false;
    const QString input = QInputDialog::getText(
        this, QStringLiteral("新建分组"),
        QStringLiteral("输入分组名称："), QLineEdit::Normal,
        QStringLiteral("新分组"), &ok);
    if (!ok) return;
    const QString name = input.trimmed();
    if (name.isEmpty()) return;
    if (!CustomGroupSource::add(name)) {
        QMessageBox::information(this, QStringLiteral("新建分组"),
                                 QStringLiteral("分组名称已存在或无效。"));
        return;
    }
    LOG_INFO << "新建自定义分组 name=" << name.toStdString();
    reload();
}

void DesktopView::renameCustomGroup(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const desktop::GroupSpec spec = m_groups[gi].spec;
    if (!CustomGroupSource::isCustomSpec(spec.id)) return;

    bool ok = false;
    const QString input = QInputDialog::getText(
        this, QStringLiteral("重命名分组"),
        QStringLiteral("输入新的分组名称："), QLineEdit::Normal,
        spec.title, &ok);
    if (!ok) return;
    const QString name = input.trimmed();
    if (name.isEmpty() || name == spec.title) return;
    if (!CustomGroupSource::rename(spec.id, name)) {
        QMessageBox::information(this, QStringLiteral("重命名分组"),
                                 QStringLiteral("名称无效或已被占用。"));
        return;
    }

    // spec id 由名称决定，重命名后要同步迁移归属与布局状态
    const QString newId = CustomGroupSource::specIdFor(name);
    for (auto it = m_overrides.begin(); it != m_overrides.end(); ++it) {
        if (it.value() == spec.id) it.value() = newId;
    }
    if (m_collapsed.contains(spec.id))
        m_collapsed.insert(newId, m_collapsed.take(spec.id));
    if (m_groupPinned.contains(spec.id))
        m_groupPinned.insert(newId, m_groupPinned.take(spec.id));
    if (m_groupPositions.contains(spec.id))
        m_groupPositions.insert(newId, m_groupPositions.take(spec.id));
    if (m_groupSizes.contains(spec.id))
        m_groupSizes.insert(newId, m_groupSizes.take(spec.id));

    QSettings s(settingsFile(), QSettings::IniFormat);
    s.beginGroup(QLatin1String("groupCollapsed"));
    if (s.contains(spec.id)) {
        const bool collapsed = s.value(spec.id).toBool();
        s.remove(spec.id);
        s.setValue(newId, collapsed);
    }
    s.endGroup();
    s.sync();

    LOG_INFO << "重命名自定义分组 old=" << spec.id.toStdString()
             << " new=" << name.toStdString();
    requestDeferredSave();
    reload();
}

void DesktopView::renameGroup(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const desktop::GroupSpec spec = m_groups[gi].spec;

    // 自定义分组的名字是它的真实身份（决定 spec id、新建列表等），
    // 沿用原来的真重命名并迁移归属；其余来源用显示名覆盖，不动 id。
    if (CustomGroupSource::isCustomSpec(spec.id)) {
        renameCustomGroup(gi);
        return;
    }

    bool ok = false;
    const QString input = QInputDialog::getText(
        this, QStringLiteral("重命名分组"),
        QStringLiteral("输入新的分组名称："), QLineEdit::Normal,
        spec.title, &ok);
    if (!ok) return;
    const QString name = input.trimmed();
    if (name.isEmpty() || name == spec.title) return;

    m_groupTitles.insert(spec.id, name);
    QSettings s(settingsFile(), QSettings::IniFormat);
    s.beginGroup(QLatin1String("groupTitles"));
    s.setValue(spec.id, name);
    s.endGroup();
    s.sync();

    LOG_INFO << "重命名分组 id=" << spec.id.toStdString()
             << " title=" << name.toStdString();
    buildGroups();
    layoutGroups();
    update();
}

void DesktopView::deleteCustomGroup(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const desktop::GroupSpec spec = m_groups[gi].spec;
    if (!CustomGroupSource::isCustomSpec(spec.id)) return;

    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除分组"),
        QStringLiteral("确定删除分组“%1”吗？\n分组内的文件不会被删除，"
                       "它们会回到自动分类。").arg(spec.title),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    CustomGroupSource::remove(spec.id);
    for (auto it = m_overrides.begin(); it != m_overrides.end(); ) {
        if (it.value() == spec.id) it = m_overrides.erase(it);
        else ++it;
    }
    m_collapsed.remove(spec.id);
    m_groupPinned.remove(spec.id);
    m_groupPositions.remove(spec.id);
    m_groupSizes.remove(spec.id);

    QSettings s(settingsFile(), QSettings::IniFormat);
    s.beginGroup(QLatin1String("groupCollapsed"));
    s.remove(spec.id);
    s.endGroup();
    s.sync();

    LOG_INFO << "删除自定义分组 id=" << spec.id.toStdString();
    requestDeferredSave();
    reload();
}

void DesktopView::saveLayout() const {
    QSettings settings(settingsFile(), QSettings::IniFormat);

    settings.beginGroup(QLatin1String("positions"));
    settings.remove(QString());
    for (const desktop::Item& it : m_items)
        settings.setValue(keyForPath(it.path), it.rect.topLeft());
    settings.endGroup();

    settings.beginGroup(QLatin1String("groupOverrides"));
    settings.remove(QString());
    for (auto it = m_overrides.constBegin(); it != m_overrides.constEnd(); ++it)
        settings.setValue(it.key(), it.value());
    settings.endGroup();
    settings.sync();

    saveGroupLayout();
}

void DesktopView::saveGroupLayout() const {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(QLatin1String("groupLayout"));
    settings.remove(QString());
    for (const desktop::Group& g : m_groups) {
        const QString k = g.spec.id;
        settings.setValue(k + QLatin1String("/pinned"), g.pinned);
        const auto pos = m_groupPositions.constFind(g.spec.id);
        if (pos != m_groupPositions.constEnd()) {
            settings.setValue(k + QLatin1String("/x"), pos.value().x());
            settings.setValue(k + QLatin1String("/y"), pos.value().y());
        }
        if (g.customSize.isValid()) {
            settings.setValue(k + QLatin1String("/w"), g.customSize.width());
            settings.setValue(k + QLatin1String("/h"), g.customSize.height());
        }
        if (g.scroll > 0)
            settings.setValue(k + QLatin1String("/scroll"), g.scroll);
    }
    settings.endGroup();
    settings.sync();
}

// ---------------------------------------------------------------- 背景（分组 / 动态壁纸）
void DesktopView::saveGroupBackgrounds() const {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(QLatin1String("groupBackgrounds"));
    settings.remove(QString());
    for (auto it = m_groupBackgroundPaths.constBegin();
         it != m_groupBackgroundPaths.constEnd(); ++it)
        settings.setValue(it.key(), it.value());
    settings.endGroup();
    settings.sync();
}

void DesktopView::syncGroupBackgrounds() {
    // QML 模式下 AnimatedImage 直接解码为 GPU 纹理，不再创建 QMovie 播放器。
    if (m_qmlActive) {
        for (BackgroundImage* bg : m_groupBackgrounds) bg->deleteLater();
        m_groupBackgrounds.clear();
        markQmlDirty();
        return;
    }

    QSet<QString> active;
    for (const desktop::Group& g : m_groups) {
        const QString path = m_groupBackgroundPaths.value(g.spec.id);
        if (path.isEmpty() || !QFileInfo::exists(path)) continue;
        active.insert(g.spec.id);

        BackgroundImage* bg = m_groupBackgrounds.value(g.spec.id, nullptr);
        if (!bg) {
            bg = new BackgroundImage(this);
            // 分组卡片虽然小，但每帧要重做圆角裁剪+投影+半透明压暗，CPU 合成很重。
            // 降到 ~6fps：观感仍是动图，明显减少重绘次数。
            bg->setNotifyInterval(160);
            // 只重绘该分组所在区域，避免动图把整块透明窗口反复刷一遍。
            const QString specId = g.spec.id;
            connect(bg, &BackgroundImage::changed, this, [this, specId] {
                for (const desktop::Group& item : m_groups) {
                    if (item.spec.id == specId) {
                        update(item.rect);
                        break;
                    }
                }
            });
            m_groupBackgrounds.insert(g.spec.id, bg);
        }
        if (bg->path() != path) bg->setPath(path);
        // 折叠的分组不显示内容，没必要继续解码 GIF（16 路省一路是一路）。
        bg->setPaused(g.collapsed || m_backgroundsPaused);
        LOG_INFO << "分组背景已应用 id=" << g.spec.id.toStdString()
                 << " rect=" << g.rect.left() << "," << g.rect.top()
                 << "," << g.rect.width() << "," << g.rect.height();
    }

    // 分组被关闭/删除时停掉对应动图，避免后台空转。
    for (auto it = m_groupBackgrounds.begin(); it != m_groupBackgrounds.end();) {
        if (!active.contains(it.key())) {
            it.value()->deleteLater();
            it = m_groupBackgrounds.erase(it);
        } else {
            ++it;
        }
    }
}

void DesktopView::chooseGroupBackground(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const QString specId = m_groups[gi].spec.id;
    const QString current = m_groupBackgroundPaths.value(specId);
    const QString start = current.isEmpty() ? QDir::homePath()
                                            : QFileInfo(current).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("设置分组背景"), start,
        QStringLiteral("图片 / GIF (*.png *.jpg *.jpeg *.bmp *.gif *.apng);;所有文件 (*.*)"));
    if (path.isEmpty()) return;

    m_groupBackgroundPaths.insert(specId, QDir::toNativeSeparators(path));
    saveGroupBackgrounds();
    syncGroupBackgrounds();
    update();
    LOG_INFO << "设置分组背景 id=" << specId.toStdString()
             << " path=" << path.toStdString();
}

void DesktopView::clearGroupBackground(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    const QString specId = m_groups[gi].spec.id;
    m_groupBackgroundPaths.remove(specId);
    saveGroupBackgrounds();
    syncGroupBackgrounds();
    update();
    LOG_INFO << "清除分组背景 id=" << specId.toStdString();
}

void DesktopView::applyWallpaperBackground() {
    const WallpaperManager::Config cfg = WallpaperManager::loadConfig();
    m_wallpaperStyle = cfg.style;
    m_wallpaperPath = cfg.path;
    if (m_qmlModel) {
        m_qmlModel->setWallpaperPath(m_wallpaperPath);
        m_qmlModel->setWallpaperStyle(m_wallpaperStyle);
    }
    markQmlDirty();
    // QML 的 AnimatedImage 直接产出 GPU 纹理，不要再启动一份 CPU QMovie。
    if (m_qmlActive) return;
    // 壁纸完全由桌面壳自绘：静态图与 GIF 都在本窗口内绘制。
    // 绝不调用 SystemParametersInfoW / 写系统壁纸，Windows 原生壁纸不受影响。
    // 全屏缩放用快速模式：Smooth 缩放整屏每帧 CPU 代价很高；分组卡片小图
    // 仍保持 Smooth。高清 GIF 已预先压到合理分辨率，Fast 放大差异可接受。
    m_wallpaperBackground.setPreferFastScale(true);
    // 全屏壁纸每帧要缩放一张 1920x1080 图铺满 2560x1440，代价远高于分组小图。
    // 降到 8fps + 慢速播放：解码与缩放量减半，观感几乎不变。
    m_wallpaperBackground.setNotifyInterval(125);
    m_wallpaperBackground.setPath(cfg.path);
}

void DesktopView::setBackgroundsPaused(bool paused) {
    if (m_qmlActive) {
        // 不要批量暂停/恢复 QML AnimatedImage：16 路 QMovie 同时重启会在松手时
        // 产生约 200ms 的主线程卡顿。QML 合成本身足够轻，让动图持续播放。
        return;
    }
    // 拖动/缩放分组时冻结所有动图：此时鼠标每移动一次就整屏重绘，
    // 若 GIF 仍在逐帧推进，解码 + 缩放 + 合成会叠加成明显卡顿。
    m_backgroundsPaused = paused;
    m_wallpaperBackground.setPaused(paused);
    for (const desktop::Group& g : m_groups) {
        BackgroundImage* bg = m_groupBackgrounds.value(g.spec.id, nullptr);
        if (!bg) continue;
        // 恢复时保持折叠分组继续冻结，不因拖动结束而无谓重启解码。
        bg->setPaused(paused || g.collapsed);
    }
}

void DesktopView::drawWallpaper(QPainter& p) {
    // 静态图与 GIF 都由桌面壳自绘（不再是"静态图交给系统壁纸"）。
    if (m_wallpaperBackground.isNull()) return;

    const QRect r = rect();
    switch (m_wallpaperStyle) {
    case 1: { // Fit
        p.fillRect(r, QColor(0, 0, 0));
        const QPixmap sc = m_wallpaperBackground.scaledFrame(
            r.size(), Qt::KeepAspectRatio);
        p.drawPixmap((r.width() - sc.width()) / 2,
                     (r.height() - sc.height()) / 2, sc);
        break;
    }
    case 2: // Stretch
        p.drawPixmap(r, m_wallpaperBackground.scaledFrame(
                            r.size(), Qt::IgnoreAspectRatio));
        break;
    case 3: // Tile
    case 4: { // Center
        // 平铺/居中不需要缩放，直接用当前帧。
        const QPixmap frame = m_wallpaperBackground.currentPixmap();
        if (frame.isNull()) return;
        if (m_wallpaperStyle == 4) {
            p.fillRect(r, QColor(0, 0, 0));
            p.drawPixmap((r.width() - frame.width()) / 2,
                         (r.height() - frame.height()) / 2, frame);
        } else {
            for (int y = 0; y < r.height(); y += frame.height())
                for (int x = 0; x < r.width(); x += frame.width())
                    p.drawPixmap(x, y, frame);
        }
        break;
    }
    default: { // Fill
        const QPixmap sc = m_wallpaperBackground.scaledFrame(
            r.size(), Qt::KeepAspectRatioByExpanding);
        p.drawPixmap((r.width() - sc.width()) / 2,
                     (r.height() - sc.height()) / 2, sc);
        break;
    }
    }
}

// ---------------------------------------------------------------- 数据加载
namespace {
// 虚拟条目的 path 都带 scheme（hot:// recent:// music:// query://），
// 桌面项是本地绝对路径；增量更新只处理后者。
bool isLocalDesktopPath(const QString& path) {
    if (path.isEmpty() || path.contains(QLatin1String("://"))) return false;
    // 虚拟条目都是带 scheme 的 URI；其余按绝对路径判定（含已删除的路径）。
    return QFileInfo(path).isAbsolute();
}

// 只保留位于两个桌面目录这一层的条目。
bool isUnderDesktop(const QString& path,
                    const QString& userDesktop, const QString& publicDesktop) {
    const QString dir = QFileInfo(path).absoluteDir().absolutePath();
    return dir.compare(userDesktop, Qt::CaseInsensitive) == 0
        || (!publicDesktop.isEmpty()
            && dir.compare(publicDesktop, Qt::CaseInsensitive) == 0);
}
} // namespace

void DesktopView::applyShellChanges(const QStringList& paths) {
    QHash<QString, QRect> oldRects;
    for (const desktop::Item& it : m_items) oldRects.insert(it.path, it.rect);

    const QString userDesktop = ShellUtils::userDesktopDir();
    const QString publicDesktop = ShellUtils::publicDesktopDir();

    bool changed = false;
    for (const QString& p : paths) {
        if (!isLocalDesktopPath(p) || !isUnderDesktop(p, userDesktop, publicDesktop))
            continue;
        const QString name = QFileInfo(p).fileName();
        if (name.compare(QLatin1String("desktop.ini"), Qt::CaseInsensitive) == 0)
            continue;

        // 找到已有条目：存在则更新图标/名称（rename 场景），不存在则移除。
        int idx = -1;
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items[i].path.compare(p, Qt::CaseInsensitive) == 0) { idx = i; break; }
        }

        if (QFileInfo::exists(p)) {
            desktop::Item it;
            it.path = p;
            it.name = ShellUtils::displayName(p);
            QFileIconProvider icons;
            it.icon = icons.icon(QFileInfo(p));
            it.pixmap = it.icon.pixmap(QSize(kIconSize, kIconSize));
            if (it.pixmap.width() > kIconSize || it.pixmap.height() > kIconSize) {
                it.pixmap = it.pixmap.scaled(QSize(kIconSize, kIconSize),
                                             Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);
            }
            if (oldRects.contains(p)) it.rect = oldRects.value(p);
            if (idx >= 0) {
                m_items[idx] = it;
            } else {
                m_items.append(it);
            }
            changed = true;
        } else if (idx >= 0) {
            m_items.removeAt(idx);
            changed = true;
        }
    }

    if (!changed) return;

    // 桌面项按与 reload() 相同的规则排序，保持视觉顺序一致。
    // 只重排本地桌面项，虚拟条目（热搜/最近/音乐/搜索）保持原样。
    std::stable_sort(m_items.begin(), m_items.end(),
                     [](const desktop::Item& a, const desktop::Item& b) {
        const bool aVirtual = a.path.contains(QLatin1String("://"));
        const bool bVirtual = b.path.contains(QLatin1String("://"));
        if (aVirtual != bVirtual) return !aVirtual;  // 桌面项在前
        if (aVirtual) return false;                   // 虚拟项相对顺序不动
        const bool ad = QFileInfo(a.path).isDir();
        const bool bd = QFileInfo(b.path).isDir();
        if (ad != bd) return ad > bd;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    m_selected.clear();
    m_pressedIndex = -1;
    if (m_groupMode) buildGroups();
    else applyFreeLayout();
    update();
    markQmlDirty();
}

void DesktopView::reload() {
    const QStringList paths = ShellUtils::desktopEntries();

    QStringList sorted = paths;
    std::sort(sorted.begin(), sorted.end(), [](const QString& a, const QString& b) {
        const bool ad = QFileInfo(a).isDir();
        const bool bd = QFileInfo(b).isDir();
        if (ad != bd) return ad > bd;
        return ShellUtils::displayName(a).compare(ShellUtils::displayName(b),
                                                  Qt::CaseInsensitive) < 0;
    });

    // 保留旧位置
    QHash<QString, QRect> oldRects;
    for (const desktop::Item& it : m_items) oldRects.insert(it.path, it.rect);

    QFileIconProvider icons;
    m_items.clear();
    m_items.reserve(sorted.size());
    for (const QString& p : sorted) {
        desktop::Item it;
        it.path = p;
        it.name = ShellUtils::displayName(p);
        it.icon = icons.icon(QFileInfo(p));
        // 预缩放位图：避免拖动时 QIcon::pixmap 反复栅格化造成卡顿
        it.pixmap = it.icon.pixmap(QSize(kIconSize, kIconSize));
        if (it.pixmap.width() > kIconSize || it.pixmap.height() > kIconSize) {
            it.pixmap = it.pixmap.scaled(QSize(kIconSize, kIconSize),
                                         Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
        }
        if (oldRects.contains(p)) it.rect = oldRects.value(p);
        m_items.push_back(it);
    }

    // 注入网络热搜虚拟条目（path 带 hot:// 前缀，由 HotSearchGroupSource 归属）
    for (const HotTopic& t : m_hotTopics) {
        desktop::Item it;
        it.path = HotSearchGroupSource::itemPath(t.platform, t.rank);
        it.name = t.title;
        it.url = t.url;
        it.hotText = t.hotText;
        it.rank = t.rank;
        if (oldRects.contains(it.path)) it.rect = oldRects.value(it.path);
        m_items.push_back(it);
    }

    // 交互式搜索结果：关键词非空时按文件名/路径实时过滤桌面条目。
    // 结果作为虚拟条目注入，不改动原文件，也不影响它们原有的分类归属。
    const QString keyword = m_querySource.keyword().trimmed();
    if (!keyword.isEmpty()) {
        int rank = 0;
        for (const QString& p : sorted) {
            const QString name = ShellUtils::displayName(p);
            if (!name.contains(keyword, Qt::CaseInsensitive)
                && !p.contains(keyword, Qt::CaseInsensitive)) {
                continue;
            }
            desktop::Item it;
            it.path = InteractiveSearchSource::itemPath(++rank);
            it.name = name;
            it.url = QUrl::fromLocalFile(p).toString();
            it.hotText = QFileInfo(p).absolutePath();
            it.rank = rank;
            if (oldRects.contains(it.path)) it.rect = oldRects.value(it.path);
            m_items.push_back(it);
        }
        LOG_INFO << "搜索结果已更新 keyword=" << keyword.toStdString()
                 << " 条数=" << rank;
    }

    // 最近文件 / 文件夹虚拟条目（列表样式，url 指向真实本地路径）
    auto injectRecent = [&](const QString& kind,
                            const QVector<RecentEntry>& entries) {
        int rank = 0;
        for (const RecentEntry& e : entries) {
            desktop::Item it;
            it.path = RecentGroupSource::itemPath(kind, e.path);
            it.name = e.name;
            it.url = QUrl::fromLocalFile(e.path).toString();
            it.rank = ++rank;
            if (oldRects.contains(it.path)) it.rect = oldRects.value(it.path);
            m_items.push_back(it);
        }
    };
    injectRecent(QStringLiteral("files"), m_recentFiles);
    injectRecent(QStringLiteral("folders"), m_recentFolders);

    // 正在播放条目：单击聚焦播放器窗口
    if (m_nowPlaying.valid()) {
        desktop::Item it;
        it.path = MusicGroupSource::itemPath();
        it.name = m_nowPlaying.title;
        it.hotText = m_nowPlaying.player;
        it.window = m_nowPlaying.hwnd;
        it.rank = 1;
        if (oldRects.contains(it.path)) it.rect = oldRects.value(it.path);
        m_items.push_back(it);
    }

    // 兼容旧 ini：旧版 groupOverrides 用路径哈希作 key，这里按当前桌面路径反查，
    // 迁移为真实路径，避免重启后覆盖丢失。
    for (const desktop::Item& it : m_items) {
        const QString hash = keyForPath(it.path);
        const auto legacy = m_overrides.constFind(hash);
        if (legacy != m_overrides.constEnd()) {
            m_overrides.insert(it.path, legacy.value());
            m_overrides.remove(hash);
        }
    }

    m_selected.clear();
    m_pressedIndex = -1;
    if (m_groupMode) buildGroups();
    else applyFreeLayout();
    update();
    markQmlDirty();
}

void DesktopView::applyFreeLayout() {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(QLatin1String("positions"));

    const int availW = qMax(1, width() - 2 * kMargin);
    const int cols = qMax(1, availW / kCellW);

    for (int i = 0; i < m_items.size(); ++i) {
        desktop::Item& it = m_items[i];
        QPoint p;
        if (settings.contains(keyForPath(it.path))) {
            p = settings.value(keyForPath(it.path)).toPoint();
        } else if (it.rect.isValid() && !it.rect.isEmpty() &&
                   it.rect.left() >= 0 && it.rect.top() >= 0) {
            p = it.rect.topLeft();
        } else {
            p = QPoint(kMargin + (i % cols) * kCellW,
                       kMargin + (i / cols) * kCellH);
        }
        if (p.x() < 0 || p.x() > width() - kCellW / 2) p.setX(kMargin);
        if (p.y() < 0 || p.y() > height() - kCellH / 2) p.setY(kMargin);
        it.rect = QRect(p, QSize(kCellW, kCellH));
    }
    settings.endGroup();
    markQmlDirty();
}

// ---------------------------------------------------------------- 分组构建
void DesktopView::buildGroups() {
    m_groups.clear();

    // 分组种类完全由注册表决定，视图不再认识"分类"枚举
    const QVector<desktop::GroupSpec> specs = m_registry.specs();
    m_groups.reserve(specs.size());
    for (const desktop::GroupSpec& spec : specs) {
        desktop::Group g;
        g.spec = spec;
        // 用户对任意分组的重命名：只覆盖显示标题，不改 spec id（来源/归属不变）。
        if (m_groupTitles.contains(spec.id))
            g.spec.title = m_groupTitles.value(spec.id);
        g.collapsed = m_collapsed.value(spec.id, false);
        g.pinned = m_groupPinned.value(spec.id, false);
        g.customSize = m_groupSizes.value(spec.id);
        // 只有热搜保留手动刷新按钮；最近记录与正在播放都由后台自动更新。
        // 列表型来源（热搜 / 最近 / 正在播放 / 搜索结果）按 1. 2. 3. 排布。
        // 自定义分组不在此列，它和分类分组一样用网格图标排布。
        g.refreshable = (spec.sourceId == m_hotSource.id());
        g.numbered = spec.sourceId == m_hotSource.id()
                  || spec.sourceId == m_recentSource.id()
                  || spec.sourceId == m_musicSource.id()
                  || spec.sourceId == m_querySource.id();
        g.scroll = m_groupScrolls.value(spec.id, 0);
        m_groups.append(g);
    }

    // 每个条目只归属一个分组；按注册表顺序取第一个命中的来源
    for (int i = 0; i < m_items.size(); ++i) {
        for (int gi = 0; gi < m_groups.size(); ++gi) {
            if (m_registry.owns(m_groups[gi].spec, m_items[i], m_overrides)) {
                m_groups[gi].items.append(i);
                break;
            }
        }
    }

    layoutGroups();
    syncGroupBackgrounds();
    markQmlDirty();
}

void DesktopView::layoutGroups() {
    GroupLayout::Viewport vp;
    vp.size = size();
    GroupLayout::layout(m_groups, m_items, m_groupPositions, vp);

    // 首次自动摆放的位置立刻固化。之后所有分组都走"保存位置原样还原"，
    // 不再因为某个分组缩放/增删条目而整体重排。
    bool inserted = false;
    for (const desktop::Group& g : m_groups) {
        if (g.rect.isEmpty() || m_groupPositions.contains(g.spec.id)) continue;
        m_groupPositions.insert(g.spec.id, g.rect.topLeft());
        inserted = true;
    }
    if (inserted) requestDeferredSave();
    markQmlDirty();
}

void DesktopView::layoutGroups(const QSet<int>& groupIndices) {
    if (groupIndices.isEmpty()) {
        layoutGroups();
        return;
    }
    GroupLayout::Viewport vp;
    vp.size = size();
    for (int gi : groupIndices) {
        if (gi < 0 || gi >= m_groups.size()) continue;
        GroupLayout::layoutOne(m_groups[gi], m_items, m_groupPositions, vp);
    }
    markQmlDirty();
}

void DesktopView::saveGroupOverridesOnly() const {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(QLatin1String("groupOverrides"));
    settings.remove(QString());
    for (auto it = m_overrides.constBegin(); it != m_overrides.constEnd(); ++it)
        settings.setValue(it.key(), it.value());
    settings.endGroup();
    settings.sync();
}

int DesktopView::owningGroup(int itemIndex) const {
    if (itemIndex < 0 || itemIndex >= m_items.size()) return -1;
    for (int gi = 0; gi < m_groups.size(); ++gi) {
        if (m_groups[gi].items.contains(itemIndex)) return gi;
    }
    return -1;
}

// ---------------------------------------------------------------- 命中/状态
int DesktopView::groupAt(const QPoint& pos) const {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        if (m_groups[i].rect.contains(pos)) return i;
    }
    return -1;
}

int DesktopView::groupHeaderAt(const QPoint& pos) const {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        if (m_groups[i].titleRect.contains(pos)) return i;
    }
    return -1;
}

int DesktopView::backgroundButtonAt(const QPoint& pos) const {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        const QRect r = GroupLayout::backgroundButtonRect(m_groups[i]);
        if (!r.isEmpty() && r.contains(pos)) return i;
    }
    return -1;
}

int DesktopView::mediaButtonAt(const QPoint& pos, int* outGroup) const {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        const desktop::Group& g = m_groups[i];
        if (g.spec.sourceId != m_musicSource.id()) continue;
        for (int b = 0; b < 3; ++b) {
            const QRect r = GroupLayout::mediaButtonRect(g, b);
            if (!r.isEmpty() && r.contains(pos)) {
                if (outGroup) *outGroup = i;
                return b + 1;   // 1=上一首 2=播放暂停 3=下一首
            }
        }
    }
    return 0;
}

DesktopView::ResizeHit DesktopView::resizeHitAt(const QPoint& pos) const {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        const int h = GroupLayout::resizeHandleAt(m_groups[i], pos);
        if (h != GroupLayout::NoHandle) return ResizeHit{ i, h };
    }
    return ResizeHit();
}

int DesktopView::itemAt(const QPoint& pos) const {
    // 倒序：后画的在上层，优先命中
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const QRect& r = m_items[i].rect;
        if (r.isEmpty() || !r.contains(pos)) continue;
        // 滚动溢出时，可视区外的条目不参与命中（防止点到被滚出去的图标）
        const int gi = owningGroup(i);
        if (gi >= 0) {
            const desktop::Group& g = m_groups[gi];
            if (!g.collapsed && g.contentHeight > g.viewHeight) {
                const QRect visible(g.rect.left(),
                                    g.rect.top() + kGroupTitleH,
                                    g.rect.width(), g.viewHeight);
                if (!r.intersects(visible)) continue;
            }
        }
        return i;
    }
    return -1;
}

void DesktopView::clearSelection() {
    m_selected.clear();
    update();
}

void DesktopView::toggleGroup(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    desktop::Group& g = m_groups[gi];
    g.collapsed = !g.collapsed;
    m_collapsed.insert(g.spec.id, g.collapsed);

    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(QLatin1String("groupCollapsed"));
    settings.setValue(g.spec.id, g.collapsed);
    settings.endGroup();
    settings.sync();

    m_selected.clear();
    // 折叠后不再让该分组的 GIF 后台解码，展开时恢复。
    if (BackgroundImage* bg = m_groupBackgrounds.value(g.spec.id, nullptr))
        bg->setPaused(g.collapsed || m_backgroundsPaused);
    layoutGroups(QSet<int>{gi});
    update();
    markQmlDirty();
}

void DesktopView::togglePin(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    desktop::Group& g = m_groups[gi];
    g.pinned = !g.pinned;
    m_groupPinned.insert(g.spec.id, g.pinned);
    if (g.pinned) m_groupPositions.insert(g.spec.id, g.rect.topLeft());
    requestDeferredSave();
    // 自由布局下固定只表示"禁止拖动"，不再触发整屏重排。
    update();
    markQmlDirty();
}

void DesktopView::moveGroup(int gi, const QPoint& delta) {
    if (gi < 0 || gi >= m_groups.size()) return;
    desktop::Group& g = m_groups[gi];
    g.rect.translate(delta);
    g.titleRect.translate(delta);
    g.pinRect.translate(delta);
    for (int idx : g.items) {
        if (idx >= 0 && idx < m_items.size()) m_items[idx].rect.translate(delta);
    }
    // 拖动整屏重绘：抗锯齿描边会画到矩形外 1~2px，局部脏区算不准会留拖影。
    // 图标位图已缓存，整屏重画只是贴图，开销很小。
    update();
    markQmlDirty();
}

void DesktopView::applyRubberBandSelection() {
    const QRect band = QRect(m_rubberOrigin, m_rubberCurrent).normalized();
    m_selected = m_rubberBaseSelection;

    for (int i = 0; i < m_items.size(); ++i) {
        const QRect& r = m_items[i].rect;
        if (r.isEmpty() || !r.intersects(band)) continue;

        // 滚动出可视区的条目不能被框选，行为和点击命中保持一致。
        const int gi = owningGroup(i);
        if (gi >= 0) {
            const desktop::Group& g = m_groups[gi];
            if (!g.collapsed && g.contentHeight > g.viewHeight) {
                const QRect visible(g.rect.left(),
                                    g.rect.top() + kGroupTitleH,
                                    g.rect.width(), g.viewHeight);
                if (!r.intersects(visible)) continue;
            }
        }

        if (m_rubberModifiers & Qt::ControlModifier) {
            if (m_selected.contains(i)) m_selected.removeAll(i);
            else m_selected.append(i);
        } else if (!m_selected.contains(i)) {
            m_selected.append(i);   // Shift / 普通框选都是累加
        }
    }
    markQmlDirty();
}

// ---------------------------------------------------------------- 绘制
void DesktopView::drawItem(QPainter& p, int i) {
    const desktop::Item& it = m_items[i];
    // 空矩形代表该图标所属分组处于折叠态，不绘制
    if (it.rect.isEmpty() || !it.rect.intersects(rect())) return;

    const QRect r = it.rect;
    const bool selected = m_selected.contains(i);
    const bool hovered = r.contains(m_hoverPos);
    const int gi = owningGroup(i);
    const QColor accent = (gi >= 0 && gi < m_groups.size())
                        ? m_groups[gi].spec.color : QColor(124, 179, 255);

    // 列表行斑马纹 + 选中/悬停微光：商业软件常见的轻量扫读节奏
    if (it.rank > 0 && !selected && !hovered && (it.rank % 2 == 0)) {
        p.setPen(Qt::NoPen);
        p.setBrush(ui::rowStripe());
        p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 8, 8);
    }
    if (selected || hovered) {
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? ui::rowSelected() : ui::rowHover());
        p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 8, 8);
        if (selected) {
            p.setPen(QPen(alphaOf(accent, 150), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 8, 8);
        }
    }

    // 列表型条目（热搜 / 最近 / 播放 / 搜索）：名次徽章 + 标题 + 热度胶囊
    if (it.rank > 0) {
        const QFont font = uiFont(12);
        const QFontMetrics fm(font);

        // 前三名用柔和的金 / 银 / 铜，其余用分组主题色，信息层级一眼可辨
        const QRect numRect(r.left() + 4, r.top() + 6, 22, r.height() - 12);
        QColor badge;
        bool darkText = false;
        switch (it.rank) {
        case 1: badge = QColor(245, 185, 66);  darkText = true; break;
        case 2: badge = QColor(199, 209, 222); darkText = true; break;
        case 3: badge = QColor(198, 126, 76); break;
        default: badge = alphaOf(accent, 88); break;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(badge);
        p.drawRoundedRect(numRect, 7, 7);
        p.setFont(uiFont(11, true));
        p.setPen(darkText ? QColor(38, 30, 12) : ui::textPrimary());
        p.drawText(numRect, Qt::AlignCenter, QString::number(it.rank));

        int hotW = 0;
        if (!it.hotText.isEmpty()) {
            p.setFont(uiFont(10));
            const QFontMetrics hfm(p.font());
            hotW = qMin(112, hfm.horizontalAdvance(it.hotText) + 16);
            const QRect hotRect(r.right() - hotW - 4, r.center().y() - 10,
                                hotW, 20);
            p.setPen(QPen(alphaOf(accent, 72), 1));
            p.setBrush(alphaOf(accent, 40));
            p.drawRoundedRect(hotRect, 10, 10);
            p.setFont(uiFont(10, true));
            p.setPen(accent.lighter(145));
            p.drawText(hotRect, Qt::AlignCenter, it.hotText);
        }

        const int textLeft = numRect.right() + 10;
        const int textW = r.right() - hotW - 10 - textLeft;
        if (textW > 20) {
            const QString text = fm.elidedText(it.name, Qt::ElideRight, textW);
            p.setFont(font);
            p.setPen(ui::textPrimary());
            p.drawText(QRect(textLeft, r.top(), textW, r.height()),
                       Qt::AlignLeft | Qt::AlignVCenter, text);
        }

        // 音乐条目：在曲目行下方叠加当前歌词行
        if (it.path == MusicGroupSource::itemPath() && m_lyrics.valid()) {
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            qint64 elapsed = m_lyricsPaused
                           ? m_lyricsPausedAt - m_lyricsStartMs
                           : nowMs - m_lyricsStartMs;
            int cur = -1;
            for (int li = 0; li < m_lyrics.lines.size(); ++li) {
                if (m_lyrics.lines[li].timeMs <= elapsed) cur = li;
                else break;
            }
            if (cur >= 0) {
                const QRect lyricRect(r.left() + 10, r.bottom() + 1,
                                      r.width() - 20, r.height() - 2);
                const QString text = m_lyrics.lines[cur].text;
                p.setFont(uiFont(11));
                p.setPen(QColor(236, 92, 140, 238));
                p.drawText(lyricRect, Qt::AlignLeft | Qt::AlignVCenter,
                           fm.elidedText(text, Qt::ElideRight, lyricRect.width()));
            }
        }
        return;
    }

    if (!it.pixmap.isNull()) {
        const QPixmap& pm = it.pixmap;
        const QRect iconRect(r.center().x() - pm.width() / 2,
                             r.top() + 6, pm.width(), pm.height());
        if (selected || hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(selected ? ui::rowSelected() : ui::rowHover());
            p.drawRoundedRect(iconRect.adjusted(-8, -8, 8, 8), 14, 14);
        }
        p.drawPixmap(iconRect, pm);
    }

    const QRect labelRect(r.left() + 3, r.top() + kIconSize + 10,
                          r.width() - 6, kLabelH);
    QTextOption to;
    to.setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    to.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    p.setFont(uiFont(12));

    // 文字下面垫一层柔和暗色胶囊，替代像素描边，任意壁纸上都干净可读
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(10, 14, 22, 118));
    p.drawRoundedRect(labelRect.adjusted(-3, -2, 3, 2), 7, 7);
    p.setPen(ui::textPrimary());
    p.drawText(labelRect, it.name, to);

    // 图标型条目上的热度徽标（如 112万）：主题色胶囊而非纯黑块
    if (!it.hotText.isEmpty()) {
        const QRect badge(r.center().x() - r.width() / 2 + 6,
                          r.top() + kIconSize - 6,
                          r.width() - 12, 20);
        p.setPen(QPen(alphaOf(accent, 90), 1));
        p.setBrush(alphaOf(accent, 62));
        p.drawRoundedRect(badge, 10, 10);
        p.setFont(uiFont(10, true));
        p.setPen(accent.lighter(150));
        p.drawText(badge, Qt::AlignCenter, it.hotText);
    }
}

void DesktopView::drawGroup(QPainter& p, const desktop::Group& g) {
    if (g.rect.isEmpty()) return;

    const int radius = kGroupRadius;
    const QColor accent = g.spec.color;
    const QRect refreshRect = GroupLayout::refreshButtonRect(g);
    const QRect bgRect = GroupLayout::backgroundButtonRect(g);
    const QRect pinRect = GroupLayout::pinButtonRect(g);
    const QRect foldRect = GroupLayout::foldButtonRect(g);
    const bool isMusicGroup = (g.spec.sourceId == m_musicSource.id());
    const QRect prevRect = isMusicGroup ? GroupLayout::mediaButtonRect(g, 0) : QRect();
    const QRect playRect = isMusicGroup ? GroupLayout::mediaButtonRect(g, 1) : QRect();
    const QRect nextRect = isMusicGroup ? GroupLayout::mediaButtonRect(g, 2) : QRect();
    const bool headerHovered = g.titleRect.contains(m_hoverPos);

    // 统一标题栏控件：24px 圆角方块，hover 微亮，选中态带主题色。
    auto drawToolButton = [&](const QRect& rect, bool hovered, bool active = false) {
        if (rect.isEmpty()) return;
        p.setPen(Qt::NoPen);
        p.setBrush(active ? alphaOf(accent, 70)
                          : (hovered ? ui::controlHover() : ui::controlIdle()));
        p.drawRoundedRect(rect, 8, 8);
        if (active) {
            p.setPen(QPen(alphaOf(accent, 150), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(rect.adjusted(0, 0, -1, -1), 8, 8);
        }
    };

    // 1) 柔和投影：两层低透明度扩散，商业软件常见的克制浮起感
    drawCardShadow(p, g.rect, radius);

    // 2) 磨砂玻璃底板：中性蓝灰渐变，不再是一整块死黑
    QLinearGradient bg(g.rect.topLeft(), g.rect.bottomLeft());
    bg.setColorAt(0.0, ui::surfaceTop());
    bg.setColorAt(1.0, ui::surfaceBottom());
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(g.rect, radius, radius);

    // 2.5) 用户自定义背景：裁进圆角卡片后叠一层上浅下深的压暗层，
    //      保证标题和条目文字在任意 GIF/图片上都清晰。
    if (BackgroundImage* background =
            m_groupBackgrounds.value(g.spec.id, nullptr)) {
        const QPixmap cover = background->scaledFrame(
            g.rect.size(), Qt::KeepAspectRatioByExpanding);
        if (!cover.isNull()) {
            QPainterPath cardClip;
            cardClip.addRoundedRect(g.rect, radius, radius);
            p.save();
            p.setClipPath(cardClip);
            p.setOpacity(0.72);
            p.drawPixmap(g.rect.left() + (g.rect.width() - cover.width()) / 2,
                         g.rect.top() + (g.rect.height() - cover.height()) / 2,
                         cover);
            p.setOpacity(1.0);
            QLinearGradient scrim(g.rect.topLeft(), g.rect.bottomLeft());
            scrim.setColorAt(0.0, QColor(8, 12, 20, 108));
            scrim.setColorAt(1.0, ui::backdropScrim());
            p.fillRect(g.rect, scrim);
            p.restore();
        }
    }

    // 3) 玻璃质感描边 + 顶部高光，统一且克制
    p.setPen(QPen(ui::cardStroke(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(g.rect.adjusted(0, 0, -1, -1), radius, radius);
    p.setPen(QPen(ui::cardHighlight(), 1));
    p.drawLine(g.rect.left() + radius, g.rect.top() + 1,
               g.rect.right() - radius, g.rect.top() + 1);

    // 4) 标题栏：左侧主题色淡染，底部一条极细分隔线
    QPainterPath header;
    header.addRoundedRect(g.titleRect, radius, radius);
    QRect cut = g.titleRect;
    cut.setTop(cut.bottom() - radius);
    QPainterPath bottomCut;
    bottomCut.addRect(cut);
    QLinearGradient wash(g.titleRect.left(), 0, g.titleRect.right(), 0);
    wash.setColorAt(0.0, alphaOf(accent, 38));
    wash.setColorAt(0.55, alphaOf(accent, 14));
    wash.setColorAt(1.0, alphaOf(accent, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(wash);
    p.drawPath(header.subtracted(bottomCut));
    p.setPen(QPen(ui::divider(), 1));
    p.drawLine(g.titleRect.left() + radius, g.titleRect.bottom(),
               g.titleRect.right() - radius, g.titleRect.bottom());

    // 左侧主题色圆点 + 一小段下划线，替代过去偏重的整条竖色带
    const int dotY = g.titleRect.center().y() - 3;
    p.setPen(Qt::NoPen);
    p.setBrush(accent.lighter(125));
    p.drawEllipse(QRect(g.titleRect.left() + 14, dotY, 6, 6));
    p.setBrush(alphaOf(accent, 170));
    p.drawRoundedRect(QRect(g.titleRect.left() + 14,
                            g.titleRect.bottom() - 2, 30, 2), 1, 1);

    // 5) 标题 + 数量胶囊：给左侧圆点留白，右侧按实际按钮组动态避让
    const QString countText = QString::number(g.items.size());
    p.setFont(uiFont(11, true));
    const QFontMetrics countFm(p.font());
    const int badgeW = qMax(26, countFm.horizontalAdvance(countText) + 16);

    p.setFont(uiFont(14, true));
    const QFontMetrics titleFm(p.font());
    const int reserve = qMax(48, g.titleRect.right() - foldRect.left() + 14);
    const QRect tr = g.titleRect.adjusted(30, 0, -reserve, 0);
    const QString title = titleFm.elidedText(
        g.spec.title, Qt::ElideRight, qMax(20, tr.width() - badgeW - 12));
    p.setPen(ui::textPrimary());
    p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, title);

    const QRect badge(tr.left() + titleFm.horizontalAdvance(title) + 10,
                      g.titleRect.center().y() - 10, badgeW, 20);
    p.setPen(QPen(alphaOf(accent, 96), 1));
    p.setBrush(alphaOf(accent, 44));
    p.drawRoundedRect(badge, 10, 10);
    p.setFont(uiFont(11, true));
    p.setPen(accent.lighter(150));
    p.drawText(badge, Qt::AlignCenter, countText);

    // 6) 折叠按钮：与其余标题栏控件同一套圆角方块
    {
        const bool hovered = headerHovered && foldRect.contains(m_hoverPos);
        drawToolButton(foldRect, hovered);
        drawButtonIcon(p, foldRect.adjusted(4, 4, -4, -4),
                       g.collapsed ? IconFoldDown : IconFoldUp, hovered);
    }

    // 7) 分组背景按钮：已设置背景时用主题色高亮，图标保持线性简洁
    {
        const bool hovered = headerHovered && bgRect.contains(m_hoverPos);
        const bool hasBg = m_groupBackgroundPaths.contains(g.spec.id);
        drawToolButton(bgRect, hovered, hasBg);
        drawButtonIcon(p, bgRect.adjusted(4, 4, -4, -4),
                       IconImage, hovered || hasBg);
    }

    // 8) 刷新按钮（仅热搜）：抓取中降低透明度，但保留统一控件底色
    if (!refreshRect.isEmpty()) {
        const bool hovered = headerHovered && refreshRect.contains(m_hoverPos);
        drawToolButton(refreshRect, hovered);
        p.save();
        p.setOpacity(m_hotRefreshing ? 0.45 : 1.0);   // 抓取中降低透明度
        drawButtonIcon(p, refreshRect.adjusted(4, 4, -4, -4),
                       IconRefresh, hovered && !m_hotRefreshing);
        p.restore();
    }

    // 9) 媒体控制按钮（仅音乐分组）：统一控件底色，播放中按钮带主题色
    if (isMusicGroup) {
        const QVector<QRect> buttons = { prevRect, playRect, nextRect };
        const int idxPlay = 1;
        for (int i = 0; i < buttons.size(); ++i) {
            const QRect& b = buttons[i];
            const bool hovered = headerHovered && b.contains(m_hoverPos);
            const bool active = (i == idxPlay && m_nowPlaying.playing && !m_lyricsPaused);
            drawToolButton(b, hovered, active);
            const ButtonIcon icon = (i == 0) ? IconPrev
                                  : (i == idxPlay)
                                        ? (active ? IconPause : IconPlay)
                                        : IconNext;
            drawButtonIcon(p, b.adjusted(4, 4, -4, -4),
                           icon, hovered || active);
        }
    }

    // 10) 图钉：实心=已固定，空心=可移动，沿用统一控件底色
    const bool pinHovered = headerHovered && pinRect.contains(m_hoverPos);
    drawToolButton(pinRect, pinHovered, g.pinned);
    drawButtonIcon(p, pinRect.adjusted(4, 4, -4, -4),
                   g.pinned ? IconPinFill : IconPin, pinHovered || g.pinned);

    // 11) 空分组状态：虚线投放区 + 引导文案（仅 showEmpty 的自定义分组）
    if (g.items.isEmpty() && g.spec.showEmpty && !g.collapsed) {
        const QRect area(kGroupPad + g.rect.left(),
                         g.rect.top() + kGroupTitleH + 8,
                         g.rect.width() - 2 * kGroupPad,
                         g.rect.height() - kGroupTitleH - 16);
        if (area.width() > 80 && area.height() > 56) {
            p.setPen(QPen(ui::divider(), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(area.adjusted(1, 1, -1, -1), 12, 12);
            p.setPen(ui::textSecondary());
            p.setFont(uiFont(12));
            p.drawText(area, Qt::AlignCenter, QStringLiteral("拖放文件到此处"));
        }
    }

    // 12) 细滚动条：4px 胶囊，轨道极淡，不抢内容注意力
    if (!g.collapsed && g.contentHeight > g.viewHeight && g.viewHeight > 0) {
        const int maxScroll = g.contentHeight - g.viewHeight;
        const int trackTop = g.rect.top() + kGroupTitleH + 6;
        const int trackH = qMax(20, g.viewHeight - 12);
        const int thumbH = qMax(24,
            trackH * g.viewHeight / qMax(1, g.contentHeight));
        const int thumbY = trackTop
            + (trackH - thumbH) * g.scroll / qMax(1, maxScroll);
        const int bx = g.rect.right() - 6;
        p.setPen(Qt::NoPen);
        p.setBrush(ui::divider());
        p.drawRoundedRect(QRect(bx, trackTop, 4, trackH), 2, 2);
        p.setBrush(alphaOf(accent, 190));
        p.drawRoundedRect(QRect(bx, thumbY, 4, thumbH), 2, 2);
    }

    // 13) 四个角的缩放抓手：低调的斜纹，提示可从任意角拉伸
    if (!g.collapsed && !g.rect.isEmpty()) {
        p.setPen(QPen(QColor(255, 255, 255, 58), 1));
        auto drawCornerGrip = [&p](const QPoint& c, int ix, int iy) {
            for (int i = 0; i < 3; ++i) {
                const int off = 4 + i * 4;
                p.drawLine(QPoint(c.x() + ix * off, c.y() + iy * 3),
                           QPoint(c.x() + ix * 3, c.y() + iy * off));
            }
        };
        drawCornerGrip(g.rect.topLeft(),     +1, +1);
        drawCornerGrip(g.rect.topRight(),    -1, +1);
        drawCornerGrip(g.rect.bottomLeft(),  +1, -1);
        drawCornerGrip(g.rect.bottomRight(), -1, -1);
    }

    // 14) 拖动目标高亮：主题色描边 + 一层柔光填充
    if (m_dropGroup >= 0 && m_dropGroup < m_groups.size() &&
        m_groups[m_dropGroup].spec.id == g.spec.id) {
        p.setPen(Qt::NoPen);
        p.setBrush(alphaOf(accent, 26));
        p.drawRoundedRect(g.rect.adjusted(2, 2, -2, -2), radius, radius);
        p.setPen(QPen(accent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(g.rect.adjusted(1, 1, -1, -1), radius, radius);
    }
}

void DesktopView::paintEvent(QPaintEvent* event) {
    // QML 场景图已经绘制全部视觉层，QPainter 路径只作为诊断回退。
    if (m_qmlActive && m_qmlWidget && m_qmlWidget->isVisible()) return;

    QPainter p(this);

    // 透明分层窗口局部重绘不会自动擦成透明，先清脏区再重画（消拖影）
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.fillRect(event->rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);

    p.setRenderHint(QPainter::Antialiasing, true);

    // GIF 动态壁纸先铺满整屏，分组卡片和图标再叠在上面。
    // 脏区裁剪：分组 GIF 各自触发局部 update，只画与脏区相交的卡片，
    // 避免 16 路动图每帧都把全部分组和条目重画一遍（此前 CPU 满载的根因）。
    const QRect dirty = event->rect();
    drawWallpaper(p);

    for (const desktop::Group& g : m_groups) {
        if (!g.rect.isEmpty() && g.rect.intersects(dirty)) drawGroup(p, g);
    }
    // 条目绘制：分组内容溢出时裁剪到可视区，滚出去的条目不越界绘制。
    // 用局部集合记录已绘制条目，避免全局循环重复绘制；无滚动时走原快路径。
    QSet<int> clippedDrawn;
    for (const desktop::Group& g : m_groups) {
        const bool needClip = m_groupMode && !g.collapsed
                           && g.contentHeight > g.viewHeight;
        if (!needClip) continue;
        const QRect visible(g.rect.left(), g.rect.top() + kGroupTitleH,
                            g.rect.width(), g.viewHeight);
        p.save();
        p.setClipRect(visible);
        for (int idx : g.items) {
            if (idx >= 0 && idx < m_items.size()) {
                drawItem(p, idx);
                clippedDrawn.insert(idx);
            }
        }
        p.restore();
    }
    for (int i = 0; i < m_items.size(); ++i) {
        if (clippedDrawn.contains(i) || !m_items[i].rect.intersects(dirty)) continue;
        drawItem(p, i);
    }

    // Windows 式半透明框选矩形：圆角 + 淡蓝填充，压在图标和卡片之上。
    if (m_rubberBandActive && m_rubberBandMoving) {
        const QRect band = QRect(m_rubberOrigin, m_rubberCurrent).normalized();
        p.setPen(QPen(QColor(158, 198, 255, 235), 1, Qt::DashLine));
        p.setBrush(QColor(84, 142, 255, 46));
        p.drawRoundedRect(band.adjusted(0, 0, -1, -1), 6, 6);
    }
}

void DesktopView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_lastSize.isEmpty()) m_lastSize = event->oldSize();
    if (m_groupMode) layoutGroups();
    else applyFreeLayout();
}

// ---------------------------------------------------------------- 鼠标交互
void DesktopView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    // 按下期间不显示 hover 高亮，避免拖动时底色跟随干扰判断
    m_hoverPos = QPoint(-1, -1);
    if (m_groupMode) {
        // 缩放手柄优先于标题栏拖动：左上/右上角与左右边缘在标题高度内也会命中
        const ResizeHit rh = resizeHitAt(event->pos());
        if (rh.handle != GroupLayout::NoHandle && rh.group >= 0
            && rh.group < m_groups.size()) {
            m_resizeGroup = rh.group;
            m_resizeHandle = rh.handle;
            m_resizeStartRect = m_groups[rh.group].rect;
            m_resizeStartPos = event->pos();
            m_pressedHeader = -1;
            m_pressedIndex = -1;
            m_movingGroup = false;
            return;
        }

        // 媒体控制按钮（音乐分组标题栏）：按下即发送命令
        const int mediaBtn = mediaButtonAt(event->pos());
        if (mediaBtn > 0) {
            m_pressedHeader = -1;
            m_pressedIndex = -1;
            m_movingGroup = false;
            MediaController::Command cmd = MediaController::Command::PlayPause;
            if (mediaBtn == 1) cmd = MediaController::Command::Previous;
            else if (mediaBtn == 3) cmd = MediaController::Command::Next;
            MediaController::send(cmd);
            return;
        }

        // 分组背景按钮：按下即弹出选图对话框
        const int bgGroup = backgroundButtonAt(event->pos());
        if (bgGroup >= 0) {
            m_pressedHeader = -1;
            m_pressedIndex = -1;
            m_movingGroup = false;
            chooseGroupBackground(bgGroup);
            return;
        }

        const int gi = groupHeaderAt(event->pos());
        if (gi >= 0 && gi < m_groups.size()) {
            // 刷新按钮在按下时立即触发，避免被标题拖动逻辑吞掉
            const QRect refreshRect = GroupLayout::refreshButtonRect(m_groups[gi]);
            if (!refreshRect.isEmpty() && refreshRect.contains(event->pos())) {
                m_pressedHeader = -1;
                m_pressedIndex = -1;
                m_movingGroup = false;
                refreshGroup(gi);
                return;
            }
            // 图钉在按下时立即切换，避免被移动/释放逻辑吞掉
            if (GroupLayout::pinButtonRect(m_groups[gi]).contains(event->pos())) {
                m_pressedHeader = -1;
                m_pressedIndex = -1;
                m_movingGroup = false;
                togglePin(gi);
                return;
            }
            m_pressedHeader = gi;
            m_movingGroup = false;
            m_pressPos = event->pos();
            m_pressedIndex = -1;
            return;
        }
    }

    m_movingGroup = false;
    const int idx = itemAt(event->pos());
    m_pressedIndex = idx;
    m_pressedHeader = -1;
    m_pressPos = event->pos();
    m_moving = false;
    m_dropGroup = -1;

    // 正在播放条目：单击把播放器窗口置前
    if (idx >= 0 && m_items[idx].window) {
        LOG_INFO << "聚焦播放器窗口 title=" << m_items[idx].name.toStdString();
        MusicWatcher::focusWindow(m_items[idx].window);
        m_pressedIndex = -1;
        return;
    }

    // 热搜/最近记录条目：单击直接打开链接或本地目标，不进入拖动/多选流程
    if (idx >= 0 && !m_items[idx].url.isEmpty()) {
        LOG_INFO << "打开条目链接 title=" << m_items[idx].name.toStdString();
        QDesktopServices::openUrl(QUrl(m_items[idx].url));
        m_pressedIndex = -1;
        return;
    }

    if (idx < 0) {
        // 空白处左键按下：进入 Windows 式拖拽框选。
        // 单击（没有拖动）仍会在 release 里清空选择。
        m_rubberBandActive = true;
        m_rubberBandMoving = false;
        m_rubberOrigin = event->pos();
        m_rubberCurrent = event->pos();
        m_rubberModifiers = event->modifiers();
        m_rubberBaseSelection =
            (m_rubberModifiers & (Qt::ControlModifier | Qt::ShiftModifier))
                ? m_selected : QVector<int>();
        return;
    }
    if (event->modifiers() & Qt::ControlModifier) {
        if (m_selected.contains(idx)) m_selected.removeAll(idx);
        else m_selected.append(idx);
    } else {
        if (!m_selected.contains(idx)) {
            m_selected.clear();
            m_selected.append(idx);
        }
    }
    m_origins.clear();
    for (int i : m_selected) {
        if (i >= 0 && i < m_items.size()) m_origins.insert(i, m_items[i].rect.topLeft());
    }
    update();
}

void DesktopView::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton)) {
        Qt::CursorShape shape = Qt::ArrowCursor;
        if (m_groupMode) {
            switch (resizeHitAt(event->pos()).handle) {
            case GroupLayout::HandleLeft:
            case GroupLayout::HandleRight:
                shape = Qt::SizeHorCursor; break;
            case GroupLayout::HandleTop:
            case GroupLayout::HandleBottom:
                shape = Qt::SizeVerCursor; break;
            case GroupLayout::HandleTopRight:
            case GroupLayout::HandleBottomLeft:
                shape = Qt::SizeBDiagCursor; break;
            case GroupLayout::HandleTopLeft:
            case GroupLayout::HandleBottomRight:
                shape = Qt::SizeFDiagCursor; break;
            default: break;
            }
        }
        setCursor(shape);
        // 自绘控件没有 QSS :hover，位置变化时重绘以更新按钮/条目高亮
        if (m_hoverPos != event->pos()) {
            m_hoverPos = event->pos();
            update();
        }
        return;
    }

    if (m_resizeGroup >= 0 && m_resizeGroup < m_groups.size()) {
        // 缩放期间卡片尺寸每帧都在变：冻结动画并切到快速缩放，避免卡顿。
        setBackgroundsPaused(true);
        GroupLayout::Viewport vp;
        vp.size = size();
        const QSize minSize = GroupLayout::minimumSize(m_groups[m_resizeGroup], vp);
        const int minW = qMin(minSize.width(), qMax(1, width() - 2 * desktop::kMargin));
        const int minH = qMin(minSize.height(), qMax(1, height() - 2 * desktop::kMargin));

        const QPoint delta = event->pos() - m_resizeStartPos;
        int L = m_resizeStartRect.left();
        int T = m_resizeStartRect.top();
        int R = m_resizeStartRect.right();
        int B = m_resizeStartRect.bottom();
        // 拉伸任意角/边时固定对侧；最小尺寸和屏幕边界只约束被拖动的一侧。
        // 这样从左上/右上角拖拽时，右下角不会跟着跑。
        if (m_resizeHandle & GroupLayout::HandleLeft)
            L = qBound(desktop::kMargin, L + delta.x(), R - minW);
        if (m_resizeHandle & GroupLayout::HandleRight)
            R = qBound(L + minW, R + delta.x(), width() - desktop::kMargin);
        if (m_resizeHandle & GroupLayout::HandleTop)
            T = qBound(desktop::kMargin, T + delta.y(), B - minH);
        if (m_resizeHandle & GroupLayout::HandleBottom)
            B = qBound(T + minH, B + delta.y(), height() - desktop::kMargin);
        const QRect r(QPoint(L, T), QPoint(R, B));

        desktop::Group& g = m_groups[m_resizeGroup];
        g.customSize = r.size();
        // 四个角都会改变左上角：只重排当前分组，其他分组和图标完全不动。
        m_groupPositions.insert(g.spec.id, r.topLeft());
        layoutGroups(QSet<int>{m_resizeGroup});
        update();
        return;
    }

    if (m_pressedHeader >= 0) {
        if (!(event->buttons() & Qt::LeftButton)) return;
        // 固定分组锁定位置，先取消固定再移动
        if (m_pressedHeader < m_groups.size() && m_groups[m_pressedHeader].pinned)
            return;
        const QPoint delta = event->pos() - m_pressPos;
        if (!m_movingGroup && (qAbs(delta.x()) > 4 || qAbs(delta.y()) > 4))
            m_movingGroup = true;
        if (m_movingGroup) {
            // 真正开始拖动才冻结动画，单击标题仍照常折叠。
            setBackgroundsPaused(true);
            moveGroup(m_pressedHeader, delta);
            m_pressPos = event->pos();   // 增量拖动，避免跳变
        }
        return;
    }

    if (m_rubberBandActive) {
        m_rubberCurrent = event->pos();
        const QRect band = QRect(m_rubberOrigin, m_rubberCurrent).normalized();
        if (!m_rubberBandMoving
            && (band.width() > 4 || band.height() > 4)) {
            m_rubberBandMoving = true;
            setBackgroundsPaused(true);
        }
        if (m_rubberBandMoving) applyRubberBandSelection();
        update();
        return;
    }

    if (m_pressedIndex < 0 || !(event->buttons() & Qt::LeftButton)) return;
    const QPoint delta = event->pos() - m_pressPos;
    if (!m_moving && (qAbs(delta.x()) > 4 || qAbs(delta.y()) > 4)) m_moving = true;
    if (!m_moving) return;
    setBackgroundsPaused(true);

    for (int idx : m_selected) {
        if (idx >= 0 && idx < m_items.size()) {
            const QPoint origin = m_origins.value(idx, m_items[idx].rect.topLeft());
            m_items[idx].rect.moveTo(origin + delta);
        }
    }

    if (m_groupMode) {
        // 分组模式：图标视觉跟随，松手按落点归类
        const int primary = m_selected.isEmpty() ? -1 : m_selected.first();
        int target = -1;
        if (primary >= 0) {
            target = groupAt(m_items[primary].rect.center());
            if (target == owningGroup(primary)) target = -1;   // 落回原组不算改分类
            if (target >= 0 && !m_registry.acceptsDrop(m_groups[target].spec))
                target = -1;   // 只读分组（如搜索组）不接受归类
        }
        m_dropGroup = target;
    }
    update();
}

void DesktopView::mouseReleaseEvent(QMouseEvent* event) {
    m_hoverPos = event->pos();
    // 松手后恢复所有动图（setPaused 内部有幂等判断，单击也会安全调用）。
    setBackgroundsPaused(false);

    if (m_resizeGroup >= 0) {
        if (m_resizeGroup < m_groups.size())
            m_groupSizes.insert(m_groups[m_resizeGroup].spec.id,
                                m_groups[m_resizeGroup].customSize);
        m_resizeGroup = -1;
        m_resizeHandle = GroupLayout::NoHandle;
        requestDeferredSave();
        update();
        return;
    }

    if (m_rubberBandActive) {
        if (!m_rubberBandMoving
            && !(m_rubberModifiers & (Qt::ControlModifier | Qt::ShiftModifier))) {
            // 空白处单击：Windows 行为是清空选择；带 Ctrl/Shift 则保留原选择。
            clearSelection();
        }
        m_rubberBandActive = false;
        m_rubberBandMoving = false;
        update();
        return;
    }

    if (m_pressedHeader >= 0) {
        const int gi = m_pressedHeader;
        if (m_movingGroup) {
            m_groupPositions.insert(m_groups[gi].spec.id, m_groups[gi].rect.topLeft());
            requestDeferredSave();
        } else {
            toggleGroup(gi);   // 轻点标题折叠/展开
        }
        m_pressedHeader = -1;
        m_movingGroup = false;
        update();
        return;
    }

    if (m_moving) {
        if (m_groupMode) {
            if (m_dropGroup >= 0 && m_dropGroup < m_groups.size()) {
                const desktop::GroupSpec& spec = m_groups[m_dropGroup].spec;
                QSet<int> affected;
                affected.insert(m_dropGroup);
                for (int idx : m_selected) {
                    if (idx < 0 || idx >= m_items.size()) continue;
                    const int from = owningGroup(idx);
                    if (from == m_dropGroup) continue;
                    if (from >= 0) {
                        m_groups[from].items.removeAll(idx);
                        affected.insert(from);
                    }
                    m_groups[m_dropGroup].items.append(idx);
                    m_registry.assign(m_items[idx].path, spec, m_overrides);
                }
                // 只写归属覆盖表：旧实现会重写全部图标坐标，条目多时明显卡顿。
                requestDeferredSave();
                layoutGroups(affected);
            }
            m_dropGroup = -1;
        } else {
            requestDeferredSave();
        }
    }
    m_pressedIndex = -1;
    m_moving = false;
    update();
}

void DesktopView::mouseDoubleClickEvent(QMouseEvent* event) {
    const int idx = itemAt(event->pos());
    if (idx >= 0 && idx < m_items.size()) {
        const desktop::Item& it = m_items[idx];
        // 虚拟条目已在单击时处理，这里不重复触发；本地文件仍保持双击打开
        if (it.url.isEmpty() && it.window == 0) ShellUtils::openPath(it.path);
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void DesktopView::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    if (m_hoverPos != QPoint(-1, -1)) {
        m_hoverPos = QPoint(-1, -1);
        update();
    }
}

void DesktopView::wheelEvent(QWheelEvent* event) {
    if (!m_groupMode) {
        QWidget::wheelEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    const int gi = groupAt(pos);
    if (gi < 0 || gi >= m_groups.size()) {
        QWidget::wheelEvent(event);
        return;
    }
    desktop::Group& g = m_groups[gi];
    if (g.collapsed || g.contentHeight <= g.viewHeight) {
        return;   // 无溢出，不消费
    }

    const int maxScroll = g.contentHeight - g.viewHeight;
    // Qt 滚轮一格 = 120；按像素增量换算，向下滚内容上移（scroll 增大）
    int dy = event->angleDelta().y();
    if (dy == 0) dy = event->pixelDelta().y();
    const int step = g.numbered ? kListRowH : (kCellH / 2);
    const int oldScroll = g.scroll;
    g.scroll = qBound(0, g.scroll - dy * step / 120, maxScroll);
    if (g.scroll == oldScroll) return;

    // 只重排该分组的条目坐标，避免整表 reload 丢失拖动中的图标
    layoutGroups(QSet<int>{gi});
    m_groupScrolls.insert(g.spec.id, g.scroll);
    requestDeferredSave();
    update();
}

void DesktopView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && m_rubberBandActive) {
        m_rubberBandActive = false;
        m_rubberBandMoving = false;
        setBackgroundsPaused(false);
        update();
        return;
    }
    if (event->key() == Qt::Key_Delete) {
        QStringList targets;
        for (int idx : m_selected) {
            if (idx >= 0 && idx < m_items.size()) targets << m_items[idx].path;
        }
        for (const QString& path : targets) ShellUtils::deleteToRecycleBin(path);
        if (!targets.isEmpty()) reload();
        return;
    }
    if (event->key() == Qt::Key_F5) {
        reload();
        return;
    }
    QWidget::keyPressEvent(event);
}

// ---------------------------------------------------------------- 右键菜单
void DesktopView::contextMenuEvent(QContextMenuEvent* event) {
    const int idx = itemAt(event->pos());
    const int gi = m_groupMode ? groupHeaderAt(event->pos()) : -1;
    QMenu menu(this);

    if (idx >= 0) {
        const desktop::Item& item = m_items[idx];
        const QString path = item.path;
        const QString url = item.url;
        const quintptr hwnd = item.window;
        const bool virtualItem = !url.isEmpty() || hwnd != 0;

        QAction* open = menu.addAction(QStringLiteral("打开"));
        connect(open, &QAction::triggered, this, [path, url, hwnd] {
            if (hwnd) MusicWatcher::focusWindow(hwnd);
            else if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
            else ShellUtils::openPath(path);
        });

        if (!virtualItem) {
            QAction* reveal = menu.addAction(QStringLiteral("在资源管理器中显示"));
            connect(reveal, &QAction::triggered, this, [path] {
                ShellUtils::showInExplorer(path);
            });
        }

        if (m_groupMode && !virtualItem) {
            menu.addSeparator();
            QMenu* moveTo = menu.addMenu(QStringLiteral("移动到分组"));
            const int current = owningGroup(idx);
            // 菜单项由注册表提供的分组规格生成，新增来源自动出现在这里
            for (int g = 0; g < m_groups.size(); ++g) {
                if (g == current || !m_registry.acceptsDrop(m_groups[g].spec)) continue;
                const desktop::GroupSpec spec = m_groups[g].spec;
                QAction* a = moveTo->addAction(spec.title);
                connect(a, &QAction::triggered, this, [this, path, spec] {
                    m_registry.assign(path, spec, m_overrides);
                    requestDeferredSave();
                    buildGroups();
                });
            }
            if (m_overrides.contains(path)) {
                QAction* reset = moveTo->addAction(QStringLiteral("恢复自动分类"));
                connect(reset, &QAction::triggered, this, [this, path] {
                    desktop::Overrides out;
                    m_registry.reset(path, m_overrides, out);
                    m_overrides = out;
                    requestDeferredSave();
                    buildGroups();
                });
            }
        }

        if (!virtualItem) {
            menu.addSeparator();
            QAction* del = menu.addAction(QStringLiteral("删除到回收站"));
            connect(del, &QAction::triggered, this, [this] {
                QStringList targets;
                for (int i : m_selected) {
                    if (i >= 0 && i < m_items.size()) targets << m_items[i].path;
                }
                for (const QString& path : targets) ShellUtils::deleteToRecycleBin(path);
                if (!targets.isEmpty()) reload();
            });
        }
    } else if (gi >= 0) {
        desktop::Group& g = m_groups[gi];
        QAction* fold = menu.addAction(g.collapsed ? QStringLiteral("展开该分组")
                                                   : QStringLiteral("折叠该分组"));
        connect(fold, &QAction::triggered, this, [this, gi] { toggleGroup(gi); });

        QAction* foldAll = menu.addAction(QStringLiteral("折叠全部分组"));
        connect(foldAll, &QAction::triggered, this, [this] {
            for (desktop::Group& grp : m_groups) {
                grp.collapsed = true;
                m_collapsed.insert(grp.spec.id, true);
            }
            QSettings s(settingsFile(), QSettings::IniFormat);
            s.beginGroup(QLatin1String("groupCollapsed"));
            for (const desktop::Group& grp : m_groups)
                s.setValue(grp.spec.id, true);
            s.endGroup();
            s.sync();
            layoutGroups();
            update();
        });
        QAction* expandAll = menu.addAction(QStringLiteral("展开全部分组"));
        connect(expandAll, &QAction::triggered, this, [this] {
            for (desktop::Group& grp : m_groups) {
                grp.collapsed = false;
                m_collapsed.insert(grp.spec.id, false);
            }
            QSettings s(settingsFile(), QSettings::IniFormat);
            s.beginGroup(QLatin1String("groupCollapsed"));
            s.remove(QString());
            s.endGroup();
            s.sync();
            layoutGroups();
            update();
        });

        menu.addSeparator();
        // 任意分组都能重命名：自定义分组改真名，其余分组改显示名。
        QAction* rename = menu.addAction(QStringLiteral("重命名该分组..."));
        connect(rename, &QAction::triggered, this,
                [this, gi] { renameGroup(gi); });

        QAction* pin = menu.addAction(g.pinned ? QStringLiteral("取消固定该分组")
                                               : QStringLiteral("固定该分组"));
        connect(pin, &QAction::triggered, this, [this, gi] { togglePin(gi); });

        QAction* resetPos = menu.addAction(QStringLiteral("重置该分组位置"));
        connect(resetPos, &QAction::triggered, this, [this, gi] {
            m_groupPositions.remove(m_groups[gi].spec.id);
            m_groupPinned.insert(m_groups[gi].spec.id, false);
            m_groups[gi].pinned = false;
            requestDeferredSave();
            layoutGroups();
            update();
        });

        // 自定义分组额外支持删除（重命名已在上面统一提供）
        if (CustomGroupSource::isCustomSpec(g.spec.id)) {
            menu.addSeparator();
            QAction* del = menu.addAction(QStringLiteral("删除该分组"));
            connect(del, &QAction::triggered, this,
                    [this, gi] { deleteCustomGroup(gi); });
        }

        // 每个分组都能设置自己的背景（静态图或 GIF 动图）
        menu.addSeparator();
        QAction* bg = menu.addAction(QStringLiteral("设置分组背景..."));
        connect(bg, &QAction::triggered, this,
                [this, gi] { chooseGroupBackground(gi); });
        if (m_groupBackgroundPaths.contains(g.spec.id)) {
            QAction* clearBg = menu.addAction(QStringLiteral("清除分组背景"));
            connect(clearBg, &QAction::triggered, this,
                    [this, gi] { clearGroupBackground(gi); });
        }
    }

    menu.addSeparator();
    QAction* groupModeAction = menu.addAction(QStringLiteral("自动分类整理"));
    groupModeAction->setCheckable(true);
    groupModeAction->setChecked(m_groupMode);
    connect(groupModeAction, &QAction::triggered, this,
            [this](bool checked) { setGroupMode(checked); });

    menu.addSeparator();
    QAction* search = menu.addAction(QStringLiteral("搜索文件..."));
    connect(search, &QAction::triggered, this, &DesktopView::startSearch);
    if (!m_querySource.keyword().isEmpty()) {
        QAction* clear = menu.addAction(QStringLiteral("清除搜索"));
        connect(clear, &QAction::triggered, this, &DesktopView::clearSearch);
    }
    QAction* newGroup = menu.addAction(QStringLiteral("新建分组..."));
    connect(newGroup, &QAction::triggered, this, &DesktopView::createCustomGroup);

    QAction* settings = menu.addAction(QStringLiteral("设置..."));
    connect(settings, &QAction::triggered, this, [this] {
        SettingsDialog dlg(this);
        connect(&dlg, &SettingsDialog::applied, this, &DesktopView::applySettings);
        connect(&dlg, &SettingsDialog::wallpaperApplied,
                this, &DesktopView::applyWallpaperBackground);
        dlg.exec();
    });

    QAction* refresh = menu.addAction(QStringLiteral("刷新"));
    connect(refresh, &QAction::triggered, this, &DesktopView::reload);

    if (HotSearchFetcher::isEnabled()) {
        QAction* refreshHot = menu.addAction(QStringLiteral("刷新网络热搜"));
        connect(refreshHot, &QAction::triggered, this, &DesktopView::refreshHotSearch);
    }

    QAction* autoStart = menu.addAction(QStringLiteral("开机自启动"));
    autoStart->setCheckable(true);
    autoStart->setChecked(m_autoStartChecked);
    connect(autoStart, &QAction::triggered, this, [this](bool checked) {
        if (AutoStart::setEnabled(checked)) m_autoStartChecked = checked;
        emit autoStartToggled(AutoStart::isEnabled());
    });

    menu.addSeparator();
    QAction* quit = menu.addAction(QStringLiteral("退出桌面"));
    connect(quit, &QAction::triggered, this, &DesktopView::exitRequested);

    menu.exec(event->globalPos());
}

// ---------------------------------------------------------------- 拖放
void DesktopView::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls()) event->acceptProposedAction();
    else QWidget::dragEnterEvent(event);
}

void DesktopView::dropEvent(QDropEvent* event) {
    const QMimeData* mime = event->mimeData();
    if (mime && mime->hasUrls()) {
        const QString destDir = ShellUtils::userDesktopDir();
        bool copied = false;
        for (const QUrl& url : mime->urls()) {
            if (!url.isLocalFile()) continue;
            const QFileInfo src(url.toLocalFile());
            if (!src.exists()) continue;
            const QString dest = destDir + QLatin1Char('/') + src.fileName();
            if (QFileInfo::exists(dest)) continue;
            bool ok = false;
            if (src.isDir()) ok = QDir().mkpath(dest) && copyRecursively(src.absoluteFilePath(), dest);
            else ok = QFile::copy(src.absoluteFilePath(), dest);
            copied = copied || ok;
        }
        if (copied) reload();
        event->acceptProposedAction();
        return;
    }
    QWidget::dropEvent(event);
}

bool DesktopView::copyRecursively(const QString& src, const QString& dst) {
    const QDir srcDir(src);
    if (!srcDir.mkpath(dst)) return false;
    const auto entries = srcDir.entryInfoList(QDir::Files | QDir::Dirs |
        QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo& fi : entries) {
        const QString target = dst + QLatin1Char('/') + fi.fileName();
        if (fi.isDir()) {
            if (!copyRecursively(fi.absoluteFilePath(), target)) return false;
        } else if (!QFile::copy(fi.absoluteFilePath(), target)) {
            return false;
        }
    }
    return true;
}
