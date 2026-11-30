#pragma once

#include <QColor>
#include <QFont>
#include <QHash>
#include <QIcon>
#include <QPixmap>
#include <QRect>
#include <QString>
#include <QVariant>
#include <QVector>

/**
 * 分组通用数据模型。
 *
 * 这里刻意不出现 Category 枚举：分组用「字符串 spec id」唯一标识，
 * 来源（分类 / 搜索 / 未来任意类型）由 IGroupSource 决定。
 * 新增一种分组展示方式时，只需实现 IGroupSource 并注册，无需改动视图与布局。
 */
namespace desktop {

// ---------------------------------------------------------------- 尺寸常量
constexpr int kCellW       = 108;
constexpr int kCellH       = 118;
constexpr int kMargin      = 16;
constexpr int kIconSize    = 64;
constexpr int kLabelH      = 34;
constexpr int kGroupPad    = 14;
constexpr int kGroupTitleH = 34;
constexpr int kGroupGap    = 16;
constexpr int kGroupMinW   = 250;

// 统一中文字体，避免各绘制点字体回退不一致
inline QFont uiFont(int pixelSize, bool bold = false) {
    QFont f;
    f.setFamilies({ QStringLiteral("Microsoft YaHei UI"),
                    QStringLiteral("Microsoft YaHei"),
                    QStringLiteral("SimHei") });
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    return f;
}

// ---------------------------------------------------------------- 数据
// 一个桌面条目
struct Item {
    QString path;
    QString name;
    QIcon   icon;      // 保留原图标，供系统图标缓存使用
    QPixmap pixmap;    // 预缩放位图，绘制时直接用
    QRect   rect;      // 相对视图的坐标
};

// 分组的静态描述（由 IGroupSource 提供）
struct GroupSpec {
    QString  id;         // 全局唯一稳定 id，持久化 key，如 "category/6"
    QString  sourceId;   // 来源 id，如 "category" / "search"
    QString  title;      // 显示标题
    QColor   color;      // 主题色
    QVariant payload;    // 来源自定义数据（分类=索引，搜索=关键词）
};

// 分组运行时实例：规格 + 成员 + 布局状态
struct Group {
    GroupSpec    spec;
    QVector<int> items;       // m_items 中的索引
    QRect        rect;
    QRect        titleRect;
    QRect        pinRect;
    bool         collapsed = false;
    bool         pinned    = false;   // 固定后位置不受自动排版影响
};

// 用户覆盖：条目路径 -> 分组 spec id。空表示按来源自动判定
using Overrides = QHash<QString, QString>;

} // namespace desktop
