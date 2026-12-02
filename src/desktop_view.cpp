#include "desktop_view.h"

#include "shell_utils.h"
#include "autostart.h"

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
#include <QFileIconProvider>
#include <QCryptographicHash>
#include <QApplication>
#include <QDebug>
#include <QTimer>
#include <QDesktopServices>
#include <cmath>
#include "logger_adapter.h"

using namespace desktop;

namespace {

// 给主题色替换透明度：绘制玻璃高光、徽章底色时统一使用。
inline QColor alphaOf(const QColor& c, int a) {
    QColor out = c;
    out.setAlpha(a);
    return out;
}

// Bento 卡片投影：多层同心圆角矩形叠加，比 QGraphicsDropShadowEffect 更轻，
// 也适用于透明分层窗口（特效类在分层窗口上不生效）。
void drawCardShadow(QPainter& p, const QRect& r, int radius) {
    p.setPen(Qt::NoPen);
    for (int layer = 6; layer >= 1; --layer) {
        p.setBrush(QColor(0, 0, 0, 5 + (6 - layer) * 5));
        p.drawRoundedRect(r.adjusted(-layer, -layer, layer, layer),
                          radius + layer, radius + layer);
    }
}

} // namespace

DesktopView::DesktopView(QWidget* parent) : QWidget(parent) {
    setObjectName(QLatin1String("desktopView"));
    setAcceptDrops(true);
    setMouseTracking(true);   // 关注边缘光标反馈，提示可拖拽调整大小
    setAutoFillBackground(false);
    m_autoStartChecked = AutoStart::isEnabled();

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

    // 热搜：先载入缓存即时展示，再启动多线程抓取刷新
    if (HotSearchFetcher::isEnabled()) {
        m_hotTopics = m_hotFetcher.loadCache();
        if (!m_hotTopics.isEmpty())
            LOG_INFO << "已载入热搜缓存 条数=" << m_hotTopics.size();

        connect(&m_hotFetcher, &HotSearchFetcher::finished,
                this, &DesktopView::onHotSearchFinished);

        // 定时刷新
        m_hotTimer = new QTimer(this);
        m_hotTimer->setInterval(HotSearchFetcher::refreshMinutes() * 60 * 1000);
        connect(m_hotTimer, &QTimer::timeout, this, &DesktopView::refreshHotSearch);
        m_hotTimer->start();

        // 启动后延迟抓取，避免阻塞窗口初始化
        QTimer::singleShot(800, this, &DesktopView::refreshHotSearch);
    }

    // 最近文件 / 文件夹：工作线程采集，定期轮询，只有结果变化时才重建分组。
    // 这一组分不需要手动刷新按钮（由后台自动更新）。
    if (RecentFetcher::isEnabled()) {
        connect(&m_recentFetcher, &RecentFetcher::finished,
                this, &DesktopView::onRecentFinished);
        m_recentTimer = new QTimer(this);
        m_recentTimer->setInterval(20000);   // 20s 轮询，工作线程里读快捷方式
        connect(m_recentTimer, &QTimer::timeout, this, [this] {
            m_recentFetcher.fetch();
        });
        m_recentTimer->start();
        QTimer::singleShot(900, this, [this] { m_recentFetcher.fetch(); });
    }

    // 正在播放：轻量轮询窗口标题，只在曲目变化时重建
    if (MusicWatcher::isEnabled()) {
        m_musicTimer = new QTimer(this);
        m_musicTimer->setInterval(MusicWatcher::intervalMs());
        connect(m_musicTimer, &QTimer::timeout, this, &DesktopView::onMusicTick);
        m_musicTimer->start();
        QTimer::singleShot(600, this, &DesktopView::onMusicTick);
    }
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

void DesktopView::loadSettings() {
    QSettings settings(settingsFile(), QSettings::IniFormat);
    m_groupMode = settings.value(QLatin1String("groupMode"), true).toBool();

    // 用户覆盖：兼容旧值（纯数字分类索引）-> "category/N"
    settings.beginGroup(QLatin1String("groupOverrides"));
    const QStringList keys = settings.allKeys();
    for (const QString& k : keys) {
        const QString specId = GroupRegistry::migrateLegacySpecId(
            settings.value(k).toString());
        if (!specId.isEmpty()) m_overrides.insert(k, specId);
    }
    settings.endGroup();

    // 折叠状态：旧 key 为分类索引，迁移为 "category/N"
    settings.beginGroup(QLatin1String("groupCollapsed"));
    const QStringList ckeys = settings.allKeys();
    for (const QString& k : ckeys) {
        m_collapsed.insert(GroupRegistry::migrateLegacySpecId(k),
                           settings.value(k).toBool());
    }
    settings.endGroup();

    // 位置与固定状态：旧 key 为分类索引，迁移为 "category/N"
    settings.beginGroup(QLatin1String("groupLayout"));
    for (const QString& k : settings.allKeys()) {
        // spec id 本身含 '/'（如 "category/6"），因此最后一个 '/' 之后才是属性名，
        // 之前的部分整体是 spec id。不能用 section('/',0,0)/section('/',1)。
        const int slash = k.lastIndexOf(QLatin1Char('/'));
        const QString specPart = slash >= 0 ? k.left(slash) : k;
        const QString tail = slash >= 0 ? k.mid(slash + 1) : QString();
        const QString migrated = GroupRegistry::migrateLegacySpecId(specPart);
        if (migrated.isEmpty()) continue;
        if (tail == QLatin1String("pinned")) {
            m_groupPinned.insert(migrated, settings.value(k).toBool());
        } else if (tail == QLatin1String("x") || tail == QLatin1String("y")) {
            QPoint& p = m_groupPositions[migrated];
            if (tail == QLatin1String("x")) p.setX(settings.value(k).toInt());
            else p.setY(settings.value(k).toInt());
        } else if (tail == QLatin1String("w") || tail == QLatin1String("h")) {
            QSize& s = m_groupSizes[migrated];
            if (tail == QLatin1String("w")) s.setWidth(settings.value(k).toInt());
            else s.setHeight(settings.value(k).toInt());
        } else if (tail == QLatin1String("scroll")) {
            m_groupScrolls.insert(migrated, settings.value(k).toInt());
        }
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

void DesktopView::onMusicTick() {
    if (!MusicWatcher::isEnabled()) return;
    const NowPlaying now = m_musicWatcher.poll();
    const bool changed = now.title != m_nowPlaying.title
                      || now.hwnd != m_nowPlaying.hwnd;
    if (!changed) return;

    m_nowPlaying = now;
    if (now.valid()) {
        LOG_INFO << "检测到正在播放 title=" << now.title.toStdString()
                 << " player=" << now.player.toStdString();
    } else {
        LOG_INFO << "未检测到播放器窗口";
    }
    reload();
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
    saveLayout();
    reload();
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
    saveLayout();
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

// ---------------------------------------------------------------- 数据加载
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
}

void DesktopView::layoutGroups() {
    GroupLayout::Viewport vp;
    vp.size = size();
    GroupLayout::layout(m_groups, m_items, m_groupPositions, vp);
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
    layoutGroups();
    update();
}

void DesktopView::togglePin(int gi) {
    if (gi < 0 || gi >= m_groups.size()) return;
    desktop::Group& g = m_groups[gi];
    g.pinned = !g.pinned;
    m_groupPinned.insert(g.spec.id, g.pinned);
    if (g.pinned) m_groupPositions.insert(g.spec.id, g.rect.topLeft());
    saveGroupLayout();
    layoutGroups();
    update();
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

    // 选中 / 悬停底色：玻璃卡片上的微光，而非实心色块
    if (selected || hovered) {
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? QColor(255, 255, 255, 58)
                            : QColor(255, 255, 255, 22));
        p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 8, 8);
    }

    // 列表型条目（热搜 / 最近 / 播放 / 搜索）：名次徽章 + 标题 + 热度胶囊
    if (it.rank > 0) {
        const QFont font = uiFont(12);
        const QFontMetrics fm(font);

        // 前三名用金 / 银 / 铜，其余用分组主题色，信息层级一眼可辨
        const QRect numRect(r.left() + 3, r.top() + 5, 24, r.height() - 10);
        QColor badge;
        bool darkText = false;
        switch (it.rank) {
        case 1: badge = QColor(255, 193, 7);  darkText = true; break;
        case 2: badge = QColor(192, 201, 212); darkText = true; break;
        case 3: badge = QColor(205, 127, 50); break;
        default: badge = alphaOf(accent, 95); break;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(badge);
        p.drawRoundedRect(numRect, 6, 6);
        p.setFont(uiFont(12, true));
        p.setPen(darkText ? QColor(48, 36, 8) : QColor(255, 255, 255, 235));
        p.drawText(numRect, Qt::AlignCenter, QString::number(it.rank));

        int hotW = 0;
        if (!it.hotText.isEmpty()) {
            p.setFont(uiFont(10));
            const QFontMetrics hfm(p.font());
            hotW = qMin(120, hfm.horizontalAdvance(it.hotText) + 14);
            const QRect hotRect(r.right() - hotW - 3, r.center().y() - 9,
                                hotW, 18);
            p.setPen(Qt::NoPen);
            p.setBrush(alphaOf(accent, 46));
            p.drawRoundedRect(hotRect, 9, 9);
            p.setFont(uiFont(10, true));
            p.setPen(accent.lighter(155));
            p.drawText(hotRect, Qt::AlignCenter, it.hotText);
        }

        const int textLeft = numRect.right() + 9;
        const int textW = r.right() - hotW - 8 - textLeft;
        if (textW > 20) {
            const QString text = fm.elidedText(it.name, Qt::ElideRight, textW);
            p.setFont(font);
            p.setPen(QColor(255, 255, 255, 240));
            p.drawText(QRect(textLeft, r.top(), textW, r.height()),
                       Qt::AlignLeft | Qt::AlignVCenter, text);
        }

        // 行间细分割线：让长列表像原生设置页一样可扫读
        p.setPen(QColor(255, 255, 255, 16));
        p.drawLine(r.left() + 4, r.bottom(), r.right() - 4, r.bottom());
        return;
    }

    if (!it.pixmap.isNull()) {
        const QPixmap& pm = it.pixmap;
        const QRect iconRect(r.center().x() - pm.width() / 2,
                             r.top() + 6, pm.width(), pm.height());
        p.drawPixmap(iconRect, pm);
    }

    const QRect labelRect(r.left() + 3, r.top() + kIconSize + 10,
                          r.width() - 6, kLabelH);
    QTextOption to;
    to.setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    to.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    p.setFont(uiFont(12));

    // 深色描边，保证任意壁纸上可读（比原先更轻，卡片本身已是暗底）
    p.setPen(QColor(0, 0, 0, 135));
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            if (dx || dy) p.drawText(labelRect.translated(dx, dy), it.name, to);
        }
    }
    p.setPen(Qt::white);
    p.drawText(labelRect, it.name, to);

    // 图标型条目上的热度徽标（如 112万）
    if (!it.hotText.isEmpty()) {
        const QRect badge(r.center().x() - r.width() / 2 + 4,
                          r.top() + kIconSize - 6,
                          r.width() - 8, 18);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(badge, 9, 9);
        p.setFont(uiFont(10, true));
        p.setPen(accent.lighter(155));
        p.drawText(badge, Qt::AlignCenter, it.hotText);
    }
}

void DesktopView::drawGroup(QPainter& p, const desktop::Group& g) {
    if (g.rect.isEmpty()) return;

    const int radius = kGroupRadius;
    const QColor accent = g.spec.color;
    const QRect refreshRect = GroupLayout::refreshButtonRect(g);
    const QRect pinRect = GroupLayout::pinButtonRect(g);
    const bool headerHovered = g.titleRect.contains(m_hoverPos);

    // 1) 柔和投影（分层叠加，透明分层窗口也能正确呈现）
    drawCardShadow(p, g.rect, radius);

    // 2) 磨砂玻璃底板：上浅下深的极细渐变，避免整块死黑
    QLinearGradient bg(g.rect.topLeft(), g.rect.bottomLeft());
    bg.setColorAt(0.0, QColor(30, 36, 49, 210));
    bg.setColorAt(1.0, QColor(12, 17, 27, 224));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(g.rect, radius, radius);

    // 玻璃质感描边：顶部高光、底部收敛
    QLinearGradient edge(g.rect.topLeft(), g.rect.bottomLeft());
    edge.setColorAt(0.0, QColor(255, 255, 255, 66));
    edge.setColorAt(0.45, QColor(255, 255, 255, 26));
    edge.setColorAt(1.0, QColor(255, 255, 255, 10));
    p.setPen(QPen(QBrush(edge), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(g.rect.adjusted(0, 0, -1, -1), radius, radius);

    // 3) 标题栏：主题色淡染 + 顶部圆角（底部平切）
    QPainterPath header;
    header.addRoundedRect(g.titleRect, radius, radius);
    QRect cut = g.titleRect;
    cut.setTop(cut.bottom() - radius);
    QPainterPath bottomCut;
    bottomCut.addRect(cut);
    p.setPen(Qt::NoPen);
    p.setBrush(alphaOf(accent, 30));
    p.drawPath(header.subtracted(bottomCut));

    // 顶部一道高光，强化玻璃厚度
    p.setPen(QPen(QColor(255, 255, 255, 46), 1));
    p.drawLine(g.titleRect.left() + radius, g.titleRect.top() + 1,
               g.titleRect.right() - radius, g.titleRect.top() + 1);
    // 标题栏分隔线
    p.setPen(QPen(QColor(255, 255, 255, 20), 1));
    p.drawLine(g.titleRect.left() + radius, g.titleRect.bottom(),
               g.titleRect.right() - radius, g.titleRect.bottom());

    // 左侧主题色渐变色条
    QLinearGradient bar(g.rect.left() + 2, g.titleRect.top() + 8,
                        g.rect.left() + 2, g.titleRect.bottom() - 8);
    bar.setColorAt(0.0, accent.lighter(140));
    bar.setColorAt(1.0, accent);
    p.setPen(Qt::NoPen);
    p.setBrush(bar);
    p.drawRoundedRect(QRect(g.rect.left() + 2, g.titleRect.top() + 8, 5,
                            g.titleRect.height() - 16), 2, 2);

    // 4) 标题 + 数量胶囊
    const QString countText = QString::number(g.items.size());
    p.setFont(uiFont(11, true));
    const QFontMetrics countFm(p.font());
    const int badgeW = qMax(24, countFm.horizontalAdvance(countText) + 14);

    p.setFont(uiFont(14, true));
    const QFontMetrics titleFm(p.font());
    const int reserve = refreshRect.isEmpty() ? 74 : 100;
    const QRect tr = g.titleRect.adjusted(18, 0, -reserve, 0);
    const QString title = titleFm.elidedText(
        g.spec.title, Qt::ElideRight, qMax(20, tr.width() - badgeW - 10));
    p.setPen(QColor(255, 255, 255, 248));
    p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, title);

    const QRect badge(tr.left() + titleFm.horizontalAdvance(title) + 8,
                      g.titleRect.center().y() - 9, badgeW, 18);
    p.setPen(QPen(alphaOf(accent, 115), 1));
    p.setBrush(alphaOf(accent, 52));
    p.drawRoundedRect(badge, 9, 9);
    p.setFont(uiFont(11, true));
    p.setPen(accent.lighter(160));
    p.drawText(badge, Qt::AlignCenter, countText);

    // 5) 折叠箭头（圆形 hover 底）
    const int cx = g.titleRect.right() - (refreshRect.isEmpty() ? 52 : 78);
    const int cy = g.titleRect.center().y();
    const QRect foldRect(cx - 11, cy - 11, 22, 22);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255,
                      headerHovered && foldRect.contains(m_hoverPos) ? 42 : 0));
    p.drawEllipse(foldRect);
    QPolygon arrow;
    if (g.collapsed) {
        arrow << QPoint(cx - 3, cy - 5) << QPoint(cx - 3, cy + 5)
              << QPoint(cx + 5, cy);
    } else {
        arrow << QPoint(cx - 5, cy - 3) << QPoint(cx + 5, cy - 3)
              << QPoint(cx, cy + 5);
    }
    p.setBrush(QColor(236, 240, 248));
    p.drawPolygon(arrow);

    // 6) 刷新按钮（仅热搜）：圆环箭头，抓取中变暗
    if (!refreshRect.isEmpty()) {
        const int alpha = m_hotRefreshing ? 105 : 235;
        const bool hovered = headerHovered && refreshRect.contains(m_hoverPos);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255,
                          hovered ? 46 : (m_hotRefreshing ? 8 : 18)));
        p.drawEllipse(refreshRect);

        const QRectF arcRect = QRectF(refreshRect).adjusted(5, 5, -5, -5);
        p.setPen(QPen(QColor(255, 255, 255, alpha), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawArc(arcRect, 45 * 16, 270 * 16);   // 右侧留缺口

        const qreal a = 315.0 * 3.14159265358979323846 / 180.0;
        const QPointF c = arcRect.center();
        const qreal rad = arcRect.width() / 2.0;
        const QPointF end(c.x() + rad * std::cos(a), c.y() + rad * std::sin(a));
        const QPointF tangent(-std::sin(a), std::cos(a));
        const QPointF tip = end + tangent * 5.0;
        const QPointF back = end - tangent;
        const QPointF normal(-tangent.y(), tangent.x());
        QPolygonF head;
        head << tip << (back + normal * 4.0) << (back - normal * 4.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, alpha));
        p.drawPolygon(head);
    }

    // 7) 图钉：实心=已固定，空心=可移动
    const bool pinHovered = headerHovered && pinRect.contains(m_hoverPos);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255,
                      pinHovered ? 46 : (g.pinned ? 28 : 12)));
    p.drawEllipse(pinRect);
    p.setPen(QPen(QColor(255, 255, 255, g.pinned ? 235 : 150), 1));
    p.setBrush(g.pinned ? accent : Qt::NoBrush);
    p.drawEllipse(QRect(pinRect.center().x() - 3, pinRect.top() + 4, 6, 6));
    p.setPen(QPen(QColor(255, 255, 255, 210), 2));
    p.drawLine(pinRect.center().x(), pinRect.top() + 10,
               pinRect.center().x(), pinRect.bottom() - 4);
    p.drawLine(pinRect.center().x() - 5, pinRect.bottom() - 4,
               pinRect.center().x() + 5, pinRect.bottom() - 4);

    // 8) 细滚动条：内容溢出时提示可滚动，位置反映当前进度
    if (!g.collapsed && g.contentHeight > g.viewHeight && g.viewHeight > 0) {
        const int maxScroll = g.contentHeight - g.viewHeight;
        const int trackTop = g.rect.top() + kGroupTitleH + 6;
        const int trackH = qMax(20, g.viewHeight - 12);
        const int thumbH = qMax(24,
            trackH * g.viewHeight / qMax(1, g.contentHeight));
        const int thumbY = trackTop
            + (trackH - thumbH) * g.scroll / qMax(1, maxScroll);
        const int bx = g.rect.right() - 5;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 24));
        p.drawRoundedRect(QRect(bx, trackTop, 3, trackH), 1, 1);
        p.setBrush(alphaOf(accent, 210));
        p.drawRoundedRect(QRect(bx, thumbY, 3, thumbH), 1, 1);
    }

    // 9) 右下角缩放抓手：低调的斜纹
    if (!g.collapsed) {
        const QPoint br = g.rect.bottomRight();
        p.setPen(QPen(QColor(255, 255, 255, 78), 1));
        for (int i = 0; i < 3; ++i) {
            const int off = 4 + i * 4;
            p.drawLine(QPoint(br.x() - off, br.y() - 3),
                       QPoint(br.x() - 3, br.y() - off));
        }
    }

    // 10) 拖动目标高亮（按稳定 id 比较，不依赖具体类型）
    if (m_dropGroup >= 0 && m_dropGroup < m_groups.size() &&
        m_groups[m_dropGroup].spec.id == g.spec.id) {
        p.setPen(QPen(accent, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(g.rect.adjusted(1, 1, -1, -1), radius, radius);
    }
}

void DesktopView::paintEvent(QPaintEvent* event) {
    QPainter p(this);

    // 透明分层窗口局部重绘不会自动擦成透明，先清脏区再重画（消拖影）
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.fillRect(event->rect(), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);

    p.setRenderHint(QPainter::Antialiasing, true);

    for (const desktop::Group& g : m_groups) {
        if (!g.rect.isEmpty() && g.rect.intersects(rect())) drawGroup(p, g);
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
        if (!clippedDrawn.contains(i)) drawItem(p, i);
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
        // 缩放手柄优先于标题栏拖动（左右边缘在标题高度内也会命中）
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
        clearSelection();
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
            case GroupLayout::HandleBottom:
                shape = Qt::SizeVerCursor; break;
            case GroupLayout::HandleBottomLeft:
                shape = Qt::SizeBDiagCursor; break;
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
        QRect r = m_resizeStartRect;
        const QPoint delta = event->pos() - m_resizeStartPos;
        if (m_resizeHandle & GroupLayout::HandleRight)  r.setRight(r.right() + delta.x());
        if (m_resizeHandle & GroupLayout::HandleLeft)   r.setLeft(r.left() + delta.x());
        if (m_resizeHandle & GroupLayout::HandleBottom) r.setBottom(r.bottom() + delta.y());

        GroupLayout::Viewport vp;
        vp.size = size();
        const QSize minSize = GroupLayout::minimumSize(m_groups[m_resizeGroup], vp);
        r.setWidth(qMax(minSize.width(), r.width()));
        r.setHeight(qMax(minSize.height(), r.height()));
        r.setLeft(qMax(desktop::kMargin, r.left()));
        r.setTop(qMax(desktop::kMargin, r.top()));
        r.setRight(qMin(width() - desktop::kMargin, r.right()));
        r.setBottom(qMin(height() - desktop::kMargin, r.bottom()));

        desktop::Group& g = m_groups[m_resizeGroup];
        g.customSize = r.size();
        // 缩放期间固定左上角，避免自动排版把正在调整的分组挪走
        m_groupPositions.insert(g.spec.id, r.topLeft());
        layoutGroups();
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
            moveGroup(m_pressedHeader, delta);
            m_pressPos = event->pos();   // 增量拖动，避免跳变
        }
        return;
    }

    if (m_pressedIndex < 0 || !(event->buttons() & Qt::LeftButton)) return;
    const QPoint delta = event->pos() - m_pressPos;
    if (!m_moving && (qAbs(delta.x()) > 4 || qAbs(delta.y()) > 4)) m_moving = true;
    if (!m_moving) return;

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

    if (m_resizeGroup >= 0) {
        if (m_resizeGroup < m_groups.size())
            m_groupSizes.insert(m_groups[m_resizeGroup].spec.id,
                                m_groups[m_resizeGroup].customSize);
        m_resizeGroup = -1;
        m_resizeHandle = GroupLayout::NoHandle;
        saveGroupLayout();
        update();
        return;
    }

    if (m_pressedHeader >= 0) {
        const int gi = m_pressedHeader;
        if (m_movingGroup) {
            m_groupPositions.insert(m_groups[gi].spec.id, m_groups[gi].rect.topLeft());
            saveGroupLayout();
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
                for (int idx : m_selected) {
                    if (idx >= 0 && idx < m_items.size())
                        m_registry.assign(m_items[idx].path, spec, m_overrides);
                }
                saveLayout();
            }
            m_dropGroup = -1;
            buildGroups();
        } else {
            saveLayout();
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
    layoutGroups();
    m_groupScrolls.insert(g.spec.id, g.scroll);
    saveGroupLayout();
    update();
}

void DesktopView::keyPressEvent(QKeyEvent* event) {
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
                    saveLayout();
                    buildGroups();
                });
            }
            if (m_overrides.contains(path)) {
                QAction* reset = moveTo->addAction(QStringLiteral("恢复自动分类"));
                connect(reset, &QAction::triggered, this, [this, path] {
                    desktop::Overrides out;
                    m_registry.reset(path, m_overrides, out);
                    m_overrides = out;
                    saveLayout();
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
        QAction* pin = menu.addAction(g.pinned ? QStringLiteral("取消固定该分组")
                                               : QStringLiteral("固定该分组"));
        connect(pin, &QAction::triggered, this, [this, gi] { togglePin(gi); });

        QAction* resetPos = menu.addAction(QStringLiteral("重置该分组位置"));
        connect(resetPos, &QAction::triggered, this, [this, gi] {
            m_groupPositions.remove(m_groups[gi].spec.id);
            m_groupPinned.insert(m_groups[gi].spec.id, false);
            m_groups[gi].pinned = false;
            saveGroupLayout();
            layoutGroups();
            update();
        });

        // 自定义分组：重命名 / 删除（与分类分组同样支持拖入、固定、缩放）
        if (CustomGroupSource::isCustomSpec(g.spec.id)) {
            menu.addSeparator();
            QAction* rename = menu.addAction(QStringLiteral("重命名该分组..."));
            connect(rename, &QAction::triggered, this,
                    [this, gi] { renameCustomGroup(gi); });
            QAction* del = menu.addAction(QStringLiteral("删除该分组"));
            connect(del, &QAction::triggered, this,
                    [this, gi] { deleteCustomGroup(gi); });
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
