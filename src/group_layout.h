#pragma once

#include "group_model.h"

#include <QHash>
#include <QPoint>
#include <QRect>
#include <QSize>

/**
 * 纯布局引擎：把分组与图标排到画布上。
 *
 * 只依赖通用模型，不依赖 QWidget 或具体分组类型，便于独立测试与复用。
 * 固定分组严格还原保存位置，未固定分组自动排版并避开已占用区域。
 */
class GroupLayout {
public:
    // 缩放手柄：只开放左右下三条边及其相邻角，避免和标题栏拖动冲突
    enum ResizeHandle {
        NoHandle    = 0,
        HandleLeft  = 1,
        HandleRight = 2,
        HandleBottom = 4,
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

    static QRect pinButtonRect(const desktop::Group& g);
    // 刷新按钮：仅 refreshable 分组返回有效矩形，其余为空矩形
    static QRect refreshButtonRect(const desktop::Group& g);

    // 命中缩放手柄（点在分组边缘 7px 内）
    static int resizeHandleAt(const desktop::Group& g, const QPoint& pos);
    // 分组最小尺寸：保证内容不被裁切
    static QSize minimumSize(const desktop::Group& g, const Viewport& vp);
};
