#include "group_layout.h"

#include <QVector>

namespace {
bool rectsOverlap(const QRect& a, const QRect& b) {
    // 缩进 2px：贴边不算重叠（分组之间有视觉间隙）
    return a.adjusted(2, 2, -2, -2).intersects(b.adjusted(2, 2, -2, -2));
}
} // namespace

QRect GroupLayout::pinButtonRect(const desktop::Group& g) {
    // 圆形按钮：距右边缘 8px，垂直居中于标题栏
    const int y = g.titleRect.top()
                + (g.titleRect.height() - 22) / 2;
    return QRect(g.titleRect.right() - 30, y, 22, 22);
}

QRect GroupLayout::refreshButtonRect(const desktop::Group& g) {
    if (!g.refreshable || g.titleRect.isEmpty()) return QRect();
    const int y = g.titleRect.top()
                + (g.titleRect.height() - 22) / 2;
    return QRect(g.titleRect.right() - 56, y, 22, 22);
}

int GroupLayout::resizeHandleAt(const desktop::Group& g, const QPoint& pos) {
    if (g.rect.isEmpty() || !g.rect.contains(pos)) return NoHandle;
    const int m = desktop::kResizeMargin;
    int h = NoHandle;
    if (pos.x() - g.rect.left() <= m)          h |= HandleLeft;
    if (g.rect.right() - pos.x() <= m)         h |= HandleRight;
    if (g.rect.bottom() - pos.y() <= m)        h |= HandleBottom;
    return h;
}

QSize GroupLayout::minimumSize(const desktop::Group& g, const Viewport& vp) {
    // 最小尺寸只保证「标题栏 + 至少一行可视内容」，绝不再按条目总数撑开。
    // 这样条目再多，分组也能被拖小，超出的部分靠滚轮滚动查看。
    const int maxW = qMax(vp.cellW + 2 * vp.pad,
                          vp.size.width() - 2 * vp.margin);
    int minW = g.numbered ? qMin(desktop::kGroupMinW, maxW)
                          : qMin(vp.cellW + 2 * vp.pad, maxW);
    if (g.collapsed) return QSize(minW, vp.titleH);

    const int rowH = g.numbered ? vp.rowH : vp.cellH;
    // 宽度不受内容列数下限约束（可拖窄到单列）；高度至少露出一行。
    minW = qMin(minW, maxW);
    return QSize(minW, vp.titleH + desktop::kMinVisibleRows * rowH + vp.pad);
}

GroupLayout::Metrics GroupLayout::metricsFor(const desktop::Group& g,
                                             const Viewport& vp) {
    Metrics m;
    const int n = g.items.size();

    if (g.numbered) {
        // 列表型分组：一行一条，宽度固定，便于显示完整标题
        m.cols  = 1;
        m.width = qMin(qMax(desktop::kListGroupW, vp.cellW),
                       qMax(vp.cellW, vp.size.width() - 2 * vp.margin));
        // 自动高度封顶 kMaxAutoList 条，超出靠滚动
        const int shown = g.collapsed ? 0 : qMin(n, desktop::kMaxAutoList);
        m.height = vp.titleH + shown * vp.rowH + (shown ? vp.pad : 0);
    } else {
        m.cols = qMin(vp.maxCols, qMax(1, n));
        m.width = qMin(qMax(vp.cellW, vp.size.width() - 2 * vp.margin),
                       m.cols * vp.cellW + 2 * vp.pad);
        // 自动高度封顶 kMaxAutoRows 行，超出靠滚动
        const int allRows = g.collapsed ? 0 : (n + m.cols - 1) / m.cols;
        const int shownRows = qMin(allRows, desktop::kMaxAutoRows);
        m.height = vp.titleH + shownRows * vp.cellH + (shownRows ? vp.pad : 0);
    }

    // 用户拖拽调整过尺寸：尊重用户尺寸，只受「标题栏+一行」下限约束，
    // 不再被内容高度撑开——这正是「分组能继续缩小」的关键。
    if (g.customSize.isValid()) {
        const QSize minSize = minimumSize(g, vp);
        m.width  = qMax(minSize.width(), g.customSize.width());
        m.height = qMax(minSize.height(), g.customSize.height());
        m.cols = g.numbered ? 1
                            : qMax(1, qMin(qMax(1, n),
                                           (m.width - 2 * vp.pad) / vp.cellW));
    }
    return m;
}

void GroupLayout::layout(QVector<desktop::Group>& groups,
                         QVector<desktop::Item>& items,
                         const QHash<QString, QPoint>& positions,
                         const Viewport& vp) {
    // 先作废旧坐标：折叠分组不会重新排布图标，若保留上次的 rect，
    // 绘制层仍会在原位画出图标，表现为"折叠了但没收缩"。
    for (desktop::Item& it : items) it.rect = QRect();

    auto clampPos = [&vp](QPoint p, int w, int h) {
        p.setX(qBound(vp.margin, p.x(), qMax(vp.margin, vp.size.width() - w - vp.margin)));
        p.setY(qBound(vp.margin, p.y(), qMax(vp.margin, vp.size.height() - h - vp.margin)));
        return p;
    };

    // 内容总高度（标题栏以下）：列表按条数、网格按行数，含底部 pad。
    auto contentHeightOf = [&vp](const desktop::Group& g, int cols) {
        const int n = g.items.size();
        if (g.collapsed || n == 0) return 0;
        if (g.numbered) return n * vp.rowH + vp.pad;
        const int rows = (n + qMax(1, cols) - 1) / qMax(1, cols);
        return rows * vp.cellH + vp.pad;
    };

    auto placeItems = [&vp, &items](desktop::Group& g, int cols) {
        if (g.collapsed) return;
        for (int i = 0; i < g.items.size(); ++i) {
            const int idx = g.items[i];
            if (idx < 0 || idx >= items.size()) continue;
            if (g.numbered) {
                const QPoint p(g.rect.left() + vp.pad,
                               g.rect.top() + vp.titleH + i * vp.rowH - g.scroll);
                items[idx].rect = QRect(p, QSize(g.rect.width() - 2 * vp.pad,
                                                 vp.rowH));
            } else {
                const QPoint p(g.rect.left() + vp.pad + (i % cols) * vp.cellW,
                               g.rect.top() + vp.titleH + (i / cols) * vp.cellH
                                   - g.scroll);
                items[idx].rect = QRect(p, QSize(vp.cellW, vp.cellH));
            }
        }
    };

    auto applyPos = [&](desktop::Group& g, const QPoint& pos,
                        const Metrics& m) {
        g.rect = QRect(clampPos(pos, m.width, m.height), QSize(m.width, m.height));
        g.titleRect = QRect(g.rect.left(), g.rect.top(), g.rect.width(), vp.titleH);
        g.pinRect = pinButtonRect(g);
        // 写回可视/内容高度，并把滚动量 clamp 到 [0, maxScroll]
        g.viewHeight = qMax(0, m.height - vp.titleH);
        g.contentHeight = contentHeightOf(g, m.cols);
        const int maxScroll = qMax(0, g.contentHeight - g.viewHeight);
        g.scroll = qBound(0, g.scroll, maxScroll);
        placeItems(g, m.cols);
    };

    QVector<QRect> occupied;

    // 1) 固定分组：严格按保存位置摆放，不参与自动排布
    for (desktop::Group& g : groups) {
        if (g.items.isEmpty() || !g.pinned) continue;
        const Metrics m = metricsFor(g, vp);
        applyPos(g, positions.value(g.spec.id, QPoint(vp.margin, vp.margin)), m);
        occupied << g.rect;
    }

    // 2) 未固定分组：优先用用户拖到的位置，否则扫描空闲网格
    for (desktop::Group& g : groups) {
        if (g.items.isEmpty() || g.pinned) continue;
        const Metrics m = metricsFor(g, vp);

        bool placed = false;
        const auto saved = positions.constFind(g.spec.id);
        if (saved != positions.constEnd()) {
            const QRect cand(clampPos(saved.value(), m.width, m.height),
                             QSize(m.width, m.height));
            bool free = true;
            for (const QRect& o : occupied) {
                if (rectsOverlap(cand, o)) { free = false; break; }
            }
            if (free) {
                applyPos(g, cand.topLeft(), m);
                placed = true;
            }
        }

        if (!placed) {
            bool found = false;
            const int maxY = qMax(vp.margin, vp.size.height() - m.height - vp.margin);
            const int maxX = qMax(vp.margin, vp.size.width() - m.width - vp.margin);
            for (int yy = vp.margin; yy <= maxY && !found; yy += vp.cellH) {
                for (int xx = vp.margin; xx <= maxX; xx += m.width + vp.gap) {
                    const QRect cand(xx, yy, m.width, m.height);
                    bool free = true;
                    for (const QRect& o : occupied) {
                        if (rectsOverlap(cand, o)) { free = false; break; }
                    }
                    if (free) {
                        applyPos(g, cand.topLeft(), m);
                        found = true;
                        break;
                    }
                }
            }
            if (!found) applyPos(g, QPoint(vp.margin, vp.margin), m);
        }

        occupied << g.rect;
    }
}
