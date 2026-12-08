#include "qml_group_model.h"

#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QFileInfo>

namespace {
enum ItemRoles {
    ItemIndexRole = Qt::UserRole + 1,
    ItemNameRole,
    ItemRectRole,
    ItemRankRole,
    ItemHotTextRole,
    ItemIconKeyRole,
    ItemSelectedRole,
    ItemHoveredRole,
    ItemLyricRole,
};

enum GroupRoles {
    IdRole = Qt::UserRole + 1,
    TitleRole,
    RectRole,
    TitleRectRole,
    ColorRole,
    CollapsedRole,
    PinnedRole,
    RefreshableRole,
    NumberedRole,
    MediaPlayingRole,
    DropTargetRole,
    RadiusRole,
    BackgroundPathRole,
    ItemsRole,
    ItemsModelRole,
    HeaderHeightRole,
    ScrollRole,
    ContentHeightRole,
    ViewHeightRole,
    FoldRectRole,
    BackgroundRectRole,
    PinRectRole,
    RefreshRectRole,
    MediaRectsRole,
};

QVector<int> allItemRoles() {
    return { ItemIndexRole, ItemNameRole, ItemRectRole, ItemRankRole,
             ItemHotTextRole, ItemIconKeyRole, ItemSelectedRole,
             ItemHoveredRole, ItemLyricRole };
}

QVector<int> allGroupRoles() {
    return { IdRole, TitleRole, RectRole, TitleRectRole, ColorRole,
             CollapsedRole, PinnedRole, RefreshableRole, NumberedRole,
             MediaPlayingRole, DropTargetRole, RadiusRole,
             BackgroundPathRole, ItemsModelRole, HeaderHeightRole,
             ScrollRole, ContentHeightRole, ViewHeightRole, FoldRectRole,
             BackgroundRectRole, PinRectRole, RefreshRectRole, MediaRectsRole };
}

bool sameItem(const QmlItemSnapshot& a, const QmlItemSnapshot& b) {
    return a.index == b.index && a.name == b.name && a.rect == b.rect
        && a.rank == b.rank && a.hotText == b.hotText
        && a.iconKey == b.iconKey && a.selected == b.selected
        && a.hovered == b.hovered && a.lyric == b.lyric;
}

bool sameGroupScalars(const QmlGroupModel::GroupSnapshot& a,
                      const QmlGroupModel::GroupSnapshot& b) {
    return a.id == b.id && a.title == b.title && a.rect == b.rect
        && a.titleRect == b.titleRect && a.color == b.color
        && a.collapsed == b.collapsed && a.pinned == b.pinned
        && a.refreshable == b.refreshable && a.numbered == b.numbered
        && a.mediaPlaying == b.mediaPlaying && a.dropTarget == b.dropTarget
        && a.radius == b.radius && a.backgroundPath == b.backgroundPath
        && a.headerHeight == b.headerHeight && a.scroll == b.scroll
        && a.contentHeight == b.contentHeight && a.viewHeight == b.viewHeight
        && a.foldRect == b.foldRect && a.backgroundRect == b.backgroundRect
        && a.pinRect == b.pinRect && a.refreshRect == b.refreshRect
        && a.mediaRects == b.mediaRects;
}
} // namespace

DesktopIconProvider::DesktopIconProvider()
    : QQuickImageProvider(QQuickImageProvider::Pixmap) {}

QPixmap DesktopIconProvider::requestPixmap(const QString& id, QSize* size,
                                           const QSize& requestedSize) {
    QMutexLocker locker(&m_mutex);
    const QPixmap src = m_pixmaps.value(id);
    if (size) *size = src.isNull() ? QSize(1, 1) : src.size();
    if (src.isNull()) return QPixmap(1, 1);
    if (requestedSize.isEmpty() || src.size() == requestedSize) return src;
    return src.scaled(requestedSize, Qt::KeepAspectRatio,
                      Qt::SmoothTransformation);
}

void DesktopIconProvider::setPixmap(const QString& id, const QPixmap& pixmap) {
    QMutexLocker locker(&m_mutex);
    m_pixmaps.insert(id, pixmap);
}

void DesktopIconProvider::removePixmap(const QString& id) {
    QMutexLocker locker(&m_mutex);
    m_pixmaps.remove(id);
}

// ---------------------------------------------------------------- 条目模型
QmlItemModel::QmlItemModel(QObject* parent) : QAbstractListModel(parent) {}

int QmlItemModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_items.size();
}

QVariant QmlItemModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return QVariant();
    const QmlItemSnapshot& item = m_items.at(index.row());
    switch (role) {
    case ItemIndexRole: return item.index;
    case ItemNameRole: return item.name;
    case ItemRectRole: return item.rect;
    case ItemRankRole: return item.rank;
    case ItemHotTextRole: return item.hotText;
    case ItemIconKeyRole: return item.iconKey;
    case ItemSelectedRole: return item.selected;
    case ItemHoveredRole: return item.hovered;
    case ItemLyricRole: return item.lyric;
    default: return QVariant();
    }
}

QHash<int, QByteArray> QmlItemModel::roleNames() const {
    QHash<int, QByteArray> roles;
    roles[ItemIndexRole] = "itemIndex";
    roles[ItemNameRole] = "name";
    roles[ItemRectRole] = "rect";
    roles[ItemRankRole] = "rank";
    roles[ItemHotTextRole] = "hotText";
    roles[ItemIconKeyRole] = "iconKey";
    roles[ItemSelectedRole] = "selected";
    roles[ItemHoveredRole] = "hovered";
    roles[ItemLyricRole] = "lyric";
    return roles;
}

void QmlItemModel::setItems(const QVector<QmlItemSnapshot>& items) {
    if (m_items.size() == items.size()) {
        int first = -1;
        int last = -1;
        for (int i = 0; i < items.size(); ++i) {
            if (!sameItem(m_items[i], items[i])) {
                if (first < 0) first = i;
                last = i;
            }
        }
        if (first < 0) return;   // 完全没变，连 QML 绑定都不惊动

        m_items = items;
        emit dataChanged(index(first), index(last), allItemRoles());
        return;
    }
    beginResetModel();
    m_items = items;
    endResetModel();
}

// ---------------------------------------------------------------- 分组模型
QmlGroupModel::QmlGroupModel(DesktopIconProvider* icons, QObject* parent)
    : QAbstractListModel(parent), m_icons(icons) {}

int QmlGroupModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_groups.size();
}

QVariant QmlGroupModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_groups.size())
        return QVariant();
    const GroupSnapshot& g = m_groups.at(index.row());
    switch (role) {
    case IdRole: return g.id;
    case TitleRole: return g.title;
    case RectRole: return g.rect;
    case TitleRectRole: return g.titleRect;
    case ColorRole: return g.color;
    case CollapsedRole: return g.collapsed;
    case PinnedRole: return g.pinned;
    case RefreshableRole: return g.refreshable;
    case NumberedRole: return g.numbered;
    case MediaPlayingRole: return g.mediaPlaying;
    case DropTargetRole: return g.dropTarget;
    case RadiusRole: return g.radius;
    case BackgroundPathRole: return g.backgroundPath;
    case ItemsRole: return itemsToVariant(g.items);
    case ItemsModelRole:
        return QVariant::fromValue<QObject*>(m_itemModels.value(index.row()));
    case HeaderHeightRole: return g.headerHeight;
    case ScrollRole: return g.scroll;
    case ContentHeightRole: return g.contentHeight;
    case ViewHeightRole: return g.viewHeight;
    case FoldRectRole: return g.foldRect;
    case BackgroundRectRole: return g.backgroundRect;
    case PinRectRole: return g.pinRect;
    case RefreshRectRole: return g.refreshRect;
    case MediaRectsRole: {
        QVariantList list;
        for (const QRect& r : g.mediaRects) list.append(r);
        return list;
    }
    default: return QVariant();
    }
}

QHash<int, QByteArray> QmlGroupModel::roleNames() const {
    QHash<int, QByteArray> roles;
    roles[IdRole] = "groupId";
    roles[TitleRole] = "title";
    roles[RectRole] = "groupRect";
    roles[TitleRectRole] = "titleRect";
    roles[ColorRole] = "groupColor";
    roles[CollapsedRole] = "collapsed";
    roles[PinnedRole] = "pinned";
    roles[RefreshableRole] = "refreshable";
    roles[NumberedRole] = "numbered";
    roles[MediaPlayingRole] = "mediaPlaying";
    roles[DropTargetRole] = "dropTarget";
    roles[RadiusRole] = "radius";
    roles[BackgroundPathRole] = "backgroundPath";
    roles[ItemsRole] = "items";
    roles[ItemsModelRole] = "itemsModel";
    roles[HeaderHeightRole] = "headerHeight";
    roles[ScrollRole] = "scroll";
    roles[ContentHeightRole] = "contentHeight";
    roles[ViewHeightRole] = "viewHeight";
    roles[FoldRectRole] = "foldRect";
    roles[BackgroundRectRole] = "backgroundRect";
    roles[PinRectRole] = "pinRect";
    roles[RefreshRectRole] = "refreshRect";
    roles[MediaRectsRole] = "mediaRects";
    return roles;
}

QVariantList QmlGroupModel::itemsToVariant(const QVector<QmlItemSnapshot>& items) {
    QVariantList list;
    list.reserve(items.size());
    for (const QmlItemSnapshot& item : items) {
        QVariantMap m;
        m["index"] = item.index;
        m["name"] = item.name;
        m["rect"] = item.rect;
        m["rank"] = item.rank;
        m["hotText"] = item.hotText;
        m["iconKey"] = item.iconKey;
        m["selected"] = item.selected;
        m["hovered"] = item.hovered;
        m["lyric"] = item.lyric;
        list.append(m);
    }
    return list;
}

QVariantMap QmlGroupModel::toVariantMap(const GroupSnapshot& s) {
    QVariantMap m;
    m["groupId"] = s.id;
    m["title"] = s.title;
    m["groupRect"] = s.rect;
    m["titleRect"] = s.titleRect;
    m["groupColor"] = s.color;
    m["collapsed"] = s.collapsed;
    m["pinned"] = s.pinned;
    m["refreshable"] = s.refreshable;
    m["numbered"] = s.numbered;
    m["mediaPlaying"] = s.mediaPlaying;
    m["dropTarget"] = s.dropTarget;
    m["radius"] = s.radius;
    m["backgroundPath"] = s.backgroundPath;
    m["headerHeight"] = s.headerHeight;
    m["scroll"] = s.scroll;
    m["contentHeight"] = s.contentHeight;
    m["viewHeight"] = s.viewHeight;
    m["foldRect"] = s.foldRect;
    m["backgroundRect"] = s.backgroundRect;
    m["pinRect"] = s.pinRect;
    m["refreshRect"] = s.refreshRect;
    m["items"] = itemsToVariant(s.items);
    return m;
}

void QmlGroupModel::setGroups(const QVariantList& groups) {
    // QML 侧不需要反向写回；绘制快照始终由 C++ 生成。
    Q_UNUSED(groups);
}

void QmlGroupModel::setGroupsFromSnapshots(const QVector<GroupSnapshot>& snapshots) {
    // 只有分组数量变化才重建卡片树；拖动/悬停/折叠都走 dataChanged。
    if (m_itemModels.size() != snapshots.size()) {
        beginResetModel();
        qDeleteAll(m_itemModels);
        m_itemModels.clear();
        m_itemModels.reserve(snapshots.size());
        for (const GroupSnapshot& s : snapshots) {
            auto* items = new QmlItemModel(this);
            items->setItems(s.items);
            m_itemModels.append(items);
        }
        m_groups = snapshots;
        endResetModel();
        return;
    }

    int first = -1;
    int last = -1;
    for (int i = 0; i < snapshots.size(); ++i) {
        if (!sameGroupScalars(m_groups[i], snapshots[i])) {
            if (first < 0) first = i;
            last = i;
        }
        m_itemModels[i]->setItems(snapshots[i].items);
    }
    m_groups = snapshots;

    if (first >= 0)
        emit dataChanged(index(first), index(last), allGroupRoles());
}

void QmlGroupModel::setWallpaperPath(const QString& path) {
    if (m_wallpaperPath == path) return;
    m_wallpaperPath = path;
    emit wallpaperPathChanged();
}

void QmlGroupModel::setWallpaperStyle(int style) {
    if (m_wallpaperStyle == style) return;
    m_wallpaperStyle = style;
    emit wallpaperStyleChanged();
}

void QmlGroupModel::setPaused(bool paused) {
    if (m_paused == paused) return;
    m_paused = paused;
    emit pausedChanged();
}

void QmlGroupModel::setRubberBand(const QRect& rect) {
    if (m_rubberBand == rect) return;
    m_rubberBand = rect;
    emit rubberBandChanged();
}

void QmlGroupModel::setRubberBandVisible(bool visible) {
    if (m_rubberBandVisible == visible) return;
    m_rubberBandVisible = visible;
    emit rubberBandVisibleChanged();
}

void QmlGroupModel::setDraggingGroup(bool dragging) {
    if (m_draggingGroup == dragging) return;
    m_draggingGroup = dragging;
    emit draggingGroupChanged();
}

QString QmlGroupModel::fileUrl(const QString& path) const {
    if (path.isEmpty()) return QString();
    return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
}

QString QmlGroupModel::iconUrl(const QString& key) const {
    if (key.isEmpty()) return QString();
    return QStringLiteral("image://desktopicon/") + key;
}

static QString spritePathFor(const QString& path) {
    if (path.isEmpty() || !path.endsWith(QStringLiteral(".gif"), Qt::CaseInsensitive))
        return QString();
    return path.chopped(4) + QStringLiteral("_sheet.png");
}

QString QmlGroupModel::spriteUrl(const QString& path) const {
    return fileUrl(spritePathFor(path));
}

bool QmlGroupModel::hasSprite(const QString& path) const {
    const QString sprite = spritePathFor(path);
    return !sprite.isEmpty() && QFileInfo::exists(sprite);
}
