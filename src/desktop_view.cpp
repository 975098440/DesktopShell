#include "desktop_view.h"

#include "shell_utils.h"
#include "autostart.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygon>
#include <QTextOption>
#include <QMenu>
#include <QAction>
#include <QMouseEvent>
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

using namespace desktop;

DesktopView::DesktopView(QWidget* parent) : QWidget(parent) {
    setObjectName(QLatin1String("desktopView"));
    setAcceptDrops(true);
    setMouseTracking(false);
    setAutoFillBackground(false);
    m_autoStartChecked = AutoStart::isEnabled();

    // 注册分组来源：新增来源只需在这里 addSource()，视图其余部分零改动。
    // 顺序即优先级：一个条目只归属第一个命中它的来源。
    // 搜索组这类"虚拟视图"应排在分类之前，才能把匹配项从分类中抽取出来；
    // 未启用时它不产生任何分组，因此不影响默认行为。
    m_registry.addSource(&m_searchSource);
    m_registry.addSource(&m_categorySource);

    loadSettings();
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
        const QString migrated = GroupRegistry::migrateLegacySpecId(
            k.section(QLatin1Char('/'), 0, 0));
        const QString tail = k.section(QLatin1Char('/'), 1);
        if (tail == QLatin1String("pinned")) {
            m_groupPinned.insert(migrated, settings.value(k).toBool());
        } else if (tail == QLatin1String("x") || tail == QLatin1String("y")) {
            QPoint& p = m_groupPositions[migrated];
            if (tail == QLatin1String("x")) p.setX(settings.value(k).toInt());
            else p.setY(settings.value(k).toInt());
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

int DesktopView::itemAt(const QPoint& pos) const {
    // 倒序：后画的在上层，优先命中
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items[i].rect.contains(pos)) return i;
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
    if (!it.rect.intersects(rect())) return;

    const bool selected = m_selected.contains(i);
    const QRect r = it.rect;

    if (selected) {
        p.setPen(QPen(QColor(255, 255, 255, 200), 1));
        p.setBrush(QColor(255, 255, 255, 55));
        p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 6, 6);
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

    // 深色描边，保证任意壁纸上可读
    p.setPen(QColor(0, 0, 0, 200));
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            if (dx || dy) p.drawText(labelRect.translated(dx, dy), it.name, to);
        }
    }
    p.setPen(Qt::white);
    p.drawText(labelRect, it.name, to);
}

void DesktopView::drawGroup(QPainter& p, const desktop::Group& g) {
    if (g.rect.isEmpty()) return;

    // 半透明深色底板
    p.setPen(QPen(QColor(255, 255, 255, 55), 1));
    p.setBrush(QColor(8, 12, 20, 165));
    p.drawRoundedRect(g.rect, 10, 10);

    // 标题底色
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 30));
    QPainterPath path;
    path.addRoundedRect(g.titleRect, 10, 10);
    QRect cut = g.titleRect;
    cut.setTop(cut.bottom() - 10);
    QPainterPath bottomCut;
    bottomCut.addRect(cut);
    p.drawPath(path.subtracted(bottomCut));

    // 左侧色条（颜色来自分组规格，来源可自定义）
    p.setBrush(g.spec.color);
    p.drawRoundedRect(QRect(g.rect.left() + 1, g.rect.top() + 7, 4,
                            kGroupTitleH - 14), 2, 2);

    // 标题文字：分组名 + 数量
    p.setFont(uiFont(14, true));
    p.setPen(QColor(255, 255, 255, 245));
    const QString title = QStringLiteral("%1  (%2)")
                              .arg(g.spec.title).arg(g.items.size());
    QTextOption to;
    to.setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    QRect tr = g.titleRect.adjusted(16, 0, -66, 0);
    p.drawText(tr, title, to);

    // 折叠箭头
    p.setFont(uiFont(14));
    const int cx = g.titleRect.right() - 54;
    const int cy = g.titleRect.center().y();
    QPolygon arrow;
    if (g.collapsed) {
        arrow << QPoint(cx - 3, cy - 5) << QPoint(cx - 3, cy + 5)
              << QPoint(cx + 5, cy);
    } else {
        arrow << QPoint(cx - 5, cy - 3) << QPoint(cx + 5, cy - 3)
              << QPoint(cx, cy + 5);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(230, 230, 230));
    p.drawPolygon(arrow);

    // 右上角图钉：实心=已固定，空心=可移动
    const QRect pr = GroupLayout::pinButtonRect(g);
    p.setPen(QPen(QColor(255, 255, 255, g.pinned ? 220 : 110), 1));
    p.setBrush(g.pinned ? g.spec.color : QColor(255, 255, 255, 35));
    p.drawRoundedRect(pr, 4, 4);

    p.setPen(QPen(QColor(255, 255, 255, 235), 1));
    p.setBrush(g.pinned ? QColor(255, 255, 255, 230) : Qt::NoBrush);
    p.drawEllipse(QRect(pr.center().x() - 3, pr.top() + 3, 6, 6));
    p.setPen(QPen(QColor(255, 255, 255, 200), 2));
    p.drawLine(pr.center().x(), pr.top() + 9, pr.center().x(), pr.bottom() - 4);
    p.drawLine(pr.center().x() - 5, pr.bottom() - 4,
               pr.center().x() + 5, pr.bottom() - 4);

    // 拖动目标高亮（按稳定 id 比较，不依赖具体类型）
    if (m_dropGroup >= 0 && m_dropGroup < m_groups.size() &&
        m_groups[m_dropGroup].spec.id == g.spec.id) {
        p.setPen(QPen(g.spec.color, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(g.rect.adjusted(1, 1, -1, -1), 10, 10);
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
    for (int i = 0; i < m_items.size(); ++i) drawItem(p, i);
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
    if (m_groupMode) {
        const int gi = groupHeaderAt(event->pos());
        if (gi >= 0 && gi < m_groups.size()) {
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
    Q_UNUSED(event);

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
        ShellUtils::openPath(m_items[idx].path);
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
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
        const QString path = m_items[idx].path;
        QAction* open = menu.addAction(QStringLiteral("打开"));
        connect(open, &QAction::triggered, this, [path] { ShellUtils::openPath(path); });

        QAction* reveal = menu.addAction(QStringLiteral("在资源管理器中显示"));
        connect(reveal, &QAction::triggered, this, [path] { ShellUtils::showInExplorer(path); });

        if (m_groupMode) {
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
    }

    menu.addSeparator();
    QAction* groupModeAction = menu.addAction(QStringLiteral("自动分类整理"));
    groupModeAction->setCheckable(true);
    groupModeAction->setChecked(m_groupMode);
    connect(groupModeAction, &QAction::triggered, this,
            [this](bool checked) { setGroupMode(checked); });

    QAction* refresh = menu.addAction(QStringLiteral("刷新"));
    connect(refresh, &QAction::triggered, this, &DesktopView::reload);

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
