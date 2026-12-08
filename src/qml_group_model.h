#pragma once

// QML 桥接模型：把 DesktopView 的分组 + 条目数据暴露给 QML 渲染层。
//
// C++ 侧继续负责数据源、布局、命中测试与交互；本模型只做"绘制快照"。
// QML 用 Repeater 渲染，Scene Graph 走 RHI(D3D11) 合成，GIF 由
// AnimatedImage 解码为 GPU 纹理，CPU 不再逐帧 QPainter 光栅化/圆角裁剪。
//
// 性能要点：拖动/悬停只触发 dataChanged，绝不 beginResetModel()；
// 只有分组数量真的变化时才重建卡片。条目数量变化只重建该分组的 item model。

#include <QAbstractListModel>
#include <QColor>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPixmap>
#include <QQuickImageProvider>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVariant>
#include <QVector>

#include "group_model.h"

struct QmlItemSnapshot {
    int index = -1;
    QString name;
    QRect rect;
    int rank = 0;
    QString hotText;
    QString iconKey;
    bool selected = false;
    bool hovered = false;
    QString lyric;
};

// QML Image 的 image://desktopicon/<key> 提供者：
// - 数字 key：桌面条目的预缩放图标
// - btn_* key：标题栏商业贴图按钮
class DesktopIconProvider : public QQuickImageProvider {
public:
    DesktopIconProvider();

    QPixmap requestPixmap(const QString& id, QSize* size,
                          const QSize& requestedSize) override;

    void setPixmap(const QString& id, const QPixmap& pixmap);
    void removePixmap(const QString& id);

private:
    mutable QMutex m_mutex;
    QHash<QString, QPixmap> m_pixmaps;
};

// 单个分组的条目模型：数量不变时只发 dataChanged，保持 QML delegate 不重建。
class QmlItemModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit QmlItemModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setItems(const QVector<QmlItemSnapshot>& items);

private:
    QVector<QmlItemSnapshot> m_items;
};

class QmlGroupModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString wallpaperPath READ wallpaperPath NOTIFY wallpaperPathChanged)
    Q_PROPERTY(int wallpaperStyle READ wallpaperStyle NOTIFY wallpaperStyleChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(QRect rubberBand READ rubberBand NOTIFY rubberBandChanged)
    Q_PROPERTY(bool rubberBandVisible READ rubberBandVisible NOTIFY rubberBandVisibleChanged)
    Q_PROPERTY(bool draggingGroup READ draggingGroup NOTIFY draggingGroupChanged)

public:
    explicit QmlGroupModel(DesktopIconProvider* icons, QObject* parent = nullptr);
    using ItemSnapshot = QmlItemSnapshot;

    struct GroupSnapshot {
        QString id;
        QString title;
        QRect rect;
        QRect titleRect;
        QColor color;
        bool collapsed = false;
        bool pinned = false;
        bool refreshable = false;
        bool numbered = false;
        bool mediaPlaying = false;
        bool dropTarget = false;
        int radius = 16;
        QString backgroundPath;
        QVector<QmlItemSnapshot> items;
        int headerHeight = 40;
        int scroll = 0;
        int contentHeight = 0;
        int viewHeight = 0;
        QRect foldRect;
        QRect backgroundRect;
        QRect pinRect;
        QRect refreshRect;
        QVector<QRect> mediaRects;
    };

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void setGroups(const QVariantList& groups);
    void setGroupsFromSnapshots(const QVector<GroupSnapshot>& snapshots);

    QString wallpaperPath() const { return m_wallpaperPath; }
    void setWallpaperPath(const QString& path);

    int wallpaperStyle() const { return m_wallpaperStyle; }
    void setWallpaperStyle(int style);

    bool paused() const { return m_paused; }
    void setPaused(bool paused);

    QRect rubberBand() const { return m_rubberBand; }
    void setRubberBand(const QRect& rect);

    bool rubberBandVisible() const { return m_rubberBandVisible; }
    void setRubberBandVisible(bool visible);

    bool draggingGroup() const { return m_draggingGroup; }
    void setDraggingGroup(bool dragging);

    // QML 路径必须是正斜杠的 file:// URL；Windows 反斜杠会被 QUrl 转义失败。
    Q_INVOKABLE QString fileUrl(const QString& path) const;
    Q_INVOKABLE QString iconUrl(const QString& key) const;
    // 精灵图集：把烘焙好的 PNG 一次性上传显存，避免 AnimatedImage/QMovie 每帧 CPU 解码。
    Q_INVOKABLE QString spriteUrl(const QString& path) const;
    Q_INVOKABLE bool hasSprite(const QString& path) const;

    static QVariantMap toVariantMap(const GroupSnapshot& s);

signals:
    void wallpaperPathChanged();
    void wallpaperStyleChanged();
    void pausedChanged();
    void rubberBandChanged();
    void rubberBandVisibleChanged();
    void draggingGroupChanged();

private:
    static QVariantList itemsToVariant(const QVector<QmlItemSnapshot>& items);

    QVector<GroupSnapshot> m_groups;
    QVector<QmlItemModel*> m_itemModels;
    QString m_wallpaperPath;
    int m_wallpaperStyle = 0;
    bool m_paused = false;
    QRect m_rubberBand;
    bool m_rubberBandVisible = false;
    bool m_draggingGroup = false;
    DesktopIconProvider* m_icons = nullptr;
};
