#pragma once

#include <QWidget>

#include "group_layout.h"
#include "group_model.h"
#include "group_registry.h"
#include "group_source.h"

#include <QHash>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

class QMenu;
class QPainter;
class QMouseEvent;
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
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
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
    void moveGroup(int gi, const QPoint& delta);
    void clearSelection();

    QString keyForPath(const QString& path) const;
    QString settingsFile() const;
    static bool copyRecursively(const QString& src, const QString& dst);

private:
    // 来源与注册表（分组类型的扩展点都集中在这里）
    CategoryGroupSource m_categorySource;
    SearchGroupSource   m_searchSource;
    GroupRegistry       m_registry;

    QVector<desktop::Item>  m_items;
    QVector<int>            m_selected;
    QVector<desktop::Group> m_groups;

    int     m_pressedIndex = -1;
    int     m_pressedHeader = -1;
    bool    m_movingGroup = false;
    QPoint  m_pressPos;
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
    int                      m_dropGroup = -1;
};
