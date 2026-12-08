#pragma once

#include "group_model.h"

#include <QHash>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QSize>

/**
 * 纯布局引擎：把分组与图标排到画布上。
 *
 * 只依赖通用模型，不依赖 QWidget 或具体分组类型，便于独立测试与复用。
 * 布局是无序的自由摆放：只要保存过位置就原样还原，不再自动重排或避让；
 * 只有首次出现、没有保存位置的分组才找一个空闲网格。
 */
class GroupLayout {
public:
    // 缩放手柄：四个角 + 左/右/下三条边。上边缘只开放两个角，
    // 避免整条标题栏都变成缩放区、抢走分组拖动。
    enum ResizeHandle {
        NoHandle    = 0,
        HandleLeft  = 1,
        HandleRight = 2,
        HandleBottom = 4,
        HandleTop    = 8,
        HandleTopLeft     = HandleLeft | HandleTop,
        HandleTopRight    = HandleRight | HandleTop,
        HandleBottomLeft  = HandleLeft | HandleBottom,
        HandleBottomRight = HandleRight | HandleBottom
    };

    struct Viewport {
        QSize size;
        int margin = desktop::kMargin;
        int gap    = desktop::kGroupGap;
        int cellW  = desktop::kCellW;
        int cellH  = desktop::kCellH;
        int pad    = desktop::kGroupPad;
        int titleH = desktop::kGroupTitleH;
        int rowH   = desktop::kListRowH;
        int maxCols = 4;
    };

    // 计算单个分组的宽高与列数
    struct Metrics {
        int width  = 0;
        int height = 0;
        int cols   = 1;
    };
    static Metrics metricsFor(const desktop::Group& g, const Viewport& vp);

    // 排布所有分组，并写回每个 item 的 rect
    static void layout(QVector<desktop::Group>& groups,
                       QVector<desktop::Item>& items,
                       const QHash<QString, QPoint>& positions,
                       const Viewport& vp);

    // 只重排指定分组：用于缩放、折叠、跨组移动后的局部更新。
    // 已有保存位置时严格还原；没有保存位置时才使用当前位置兜底。
    static void layoutOne(desktop::Group& g,
                          QVector<desktop::Item>& items,
                          const QHash<QString, QPoint>& positions,
                          const Viewport& vp);

    static QRect pinButtonRect(const desktop::Group& g);
    // 设置分组背景按钮：所有分组都有，位于图钉左侧
    static QRect backgroundButtonRect(const desktop::Group& g);
    // 刷新按钮：仅 refreshable 分组返回有效矩形，其余为空矩形
    static QRect refreshButtonRect(const desktop::Group& g);
    // 音乐控制按钮：仅 sourceId=="music" 的分组返回有效矩形。
    // index: 0=上一首 1=播放暂停 2=下一首
    static QRect mediaButtonRect(const desktop::Group& g, int index);
    // 折叠按钮：所有分组都有，位于标题栏按钮组最左侧
    static QRect foldButtonRect(const desktop::Group& g);

    // 命中缩放手柄（点在分组边缘 7px 内）
    static int resizeHandleAt(const desktop::Group& g, const QPoint& pos);
    // 分组最小尺寸：保证内容不被裁切
    static QSize minimumSize(const desktop::Group& g, const Viewport& vp);
};
