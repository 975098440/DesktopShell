#pragma once

#include "visual_theme.h"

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
// 统一从 ui_theme 取视觉尺度，保证卡片/控件/间距遵循同一套 8px 栅格。
constexpr int kCellW       = ui::kCellWidth;
constexpr int kCellH       = ui::kCellHeight;
constexpr int kMargin      = 16;
constexpr int kIconSize    = ui::kIconSize;
constexpr int kLabelH      = ui::kLabelHeight;
constexpr int kGroupPad    = ui::kCardPadding;
constexpr int kGroupTitleH = ui::kHeaderHeight;
constexpr int kGroupRadius = ui::kCardRadius;
constexpr int kGroupGap    = ui::kCardGap;
constexpr int kGroupMinW   = 250;
constexpr int kListRowH    = ui::kListRowHeight;
constexpr int kListGroupW  = ui::kListGroupWidth;
constexpr int kResizeMargin = 7;   // 分组边缘可拖拽调整大小的感应宽度
constexpr int kMaxAutoRows  = 3;   // 网格分组自动高度上限（行数），超出靠滚动
constexpr int kMaxAutoList  = 6;   // 列表分组自动高度上限（条目数），超出靠滚动
constexpr int kMinVisibleRows = 1; // 分组可缩到的最小可视行数（至少露出一行）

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
    QString url;       // 关联链接（热搜条目用；本地文件为空）
    QString hotText;   // 热度描述（热搜条目用；其余为空）
    int     rank = 0;  // 列表序号（热搜条目从 1 开始；本地文件为 0）
    quintptr window = 0;  // 关联窗口句柄（正在播放项：单击聚焦播放器）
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
    // 即使没有任何条目也要显示出来（自定义分组刚建好时为空，必须可见才能拖入文件）。
    // 默认 false：分类等来源的空分组不占位，避免桌面铺满空卡片。
    bool     showEmpty = false;
};

// 分组运行时实例：规格 + 成员 + 布局状态
struct Group {
    GroupSpec    spec;
    QVector<int> items;       // m_items 中的索引
    QRect        rect;
    QRect        titleRect;
    QRect        pinRect;
    QSize        customSize;  // 用户拖拽调整后的尺寸；无效表示自动排版
    bool         collapsed   = false;
    bool         pinned      = false;   // 固定后位置不受自动排版影响
    bool         refreshable = false;   // 标题栏是否显示刷新按钮（动态类分组）
    bool         numbered    = false;   // 条目按 1. 2. 3. 列表排布

    // 滚动状态：分组可缩到小于内容高度，超出部分用滚轮滚动查看。
    // scroll = 已向下滚动的像素；contentHeight/viewHeight 由布局写入，供裁剪与滚动条使用。
    int          scroll       = 0;
    int          contentHeight = 0;   // 内容总高（标题栏以下，不含标题栏）
    int          viewHeight   = 0;    // 可视内容区高度（rect.height() - titleH）
};

// 用户覆盖：条目路径 -> 分组 spec id。空表示按来源自动判定
using Overrides = QHash<QString, QString>;

} // namespace desktop
