#include "group_layout.h"

#include <QVector>

namespace {
bool rectsOverlap(const QRect& a, const QRect& b) {
    // 缩进 2px：贴边不算重叠（分组之间有视觉间隙）
    return a.adjusted(2, 2, -2, -2).intersects(b.adjusted(2, 2, -2, -2));
}
} // namespace

QRect GroupLayout::pinButtonRect(const desktop::Group& g) {
    return QRect(g.titleRect.right() - 30, g.titleRect.top() + 7, 20, 20);
}

GroupLayout::Metrics GroupLayout::metricsFor(const desktop::Group& g,
                                             const Viewport& vp) {
    Metrics m;
    const int n = g.items.size();
    m.cols = qMin(vp.maxCols, qMax(1, n));
    m.width = qMin(qMax(vp.cellW, vp.size.width() - 2 * vp.margin),
                   m.cols * vp.cellW + 2 * vp.pad);
    const int rows = g.collapsed ? 0 : (n + m.cols - 1) / m.cols;
    m.height = vp.titleH + (g.collapsed ? 0 : rows * vp.cellH + vp.pad);
    return m;
}

void GroupLayout::layout(QVector<desktop::Group>& groups,
                         QVector<desktop::Item>& items,
                         const QHash<QString, QPoint>& positions,
                         const Viewport& vp) {
    auto clampPos = [&vp](QPoint p, int w, int h) {
        p.setX(qBound(vp.margin, p.x(), qMax(vp.margin, vp.size.width() - w - vp.margin)));
        p.setY(qBound(vp.margin, p.y(), qMax(vp.margin, vp.size.height() - h - vp.margin)));
        return p;
    };

    auto placeItems = [&vp, &items](desktop::Group& g, int cols) {
        if (g.collapsed) return;
        for (int i = 0; i < g.items.size(); ++i) {
            const QPoint p(g.rect.left() + vp.pad + (i % cols) * vp.cellW,
                           g.rect.top() + vp.titleH + (i / cols) * vp.cellH);
            const int idx = g.items[i];
            if (idx >= 0 && idx < items.size())
                items[idx].rect = QRect(p, QSize(vp.cellW, vp.cellH));
        }
    };

    auto applyPos = [&](desktop::Group& g, const QPoint& pos,
                        const Metrics& m) {
        g.rect = QRect(clampPos(pos, m.width, m.height), QSize(m.width, m.height));
        g.titleRect = QRect(g.rect.left(), g.rect.top(), g.rect.width(), vp.titleH);
        g.pinRect = pinButtonRect(g);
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
