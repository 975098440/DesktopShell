#include "group_layout.h"

#include <QVector>

namespace {
bool rectsOverlap(const QRect& a, const QRect& b) {
    // 缩进 2px：贴边不算重叠（分组之间有视觉间隙）
    return a.adjusted(2, 2, -2, -2).intersects(b.adjusted(2, 2, -2, -2));
}

QRect clampPosition(const QPoint& p, int w, int h,
                    const GroupLayout::Viewport& vp) {
    QPoint out = p;
    out.setX(qBound(vp.margin, out.x(),
                    qMax(vp.margin, vp.size.width() - w - vp.margin)));
    out.setY(qBound(vp.margin, out.y(),
                    qMax(vp.margin, vp.size.height() - h - vp.margin)));
    return QRect(out, QSize(w, h));
}

int contentHeightOf(const desktop::Group& g, int cols,
                    const GroupLayout::Viewport& vp) {
    const int n = g.items.size();
    if (g.collapsed || n == 0) return 0;
    if (g.numbered) return n * vp.rowH + vp.pad;
    const int rows = (n + qMax(1, cols) - 1) / qMax(1, cols);
    return rows * vp.cellH + vp.pad;
}

void clearGroupItems(desktop::Group& g, QVector<desktop::Item>& items) {
    for (int idx : g.items) {
        if (idx >= 0 && idx < items.size()) items[idx].rect = QRect();
    }
}

void applyLayout(desktop::Group& g, QVector<desktop::Item>& items,
                 const QPoint& pos, const GroupLayout::Metrics& m,
                 const GroupLayout::Viewport& vp) {
    clearGroupItems(g, items);
    g.rect = clampPosition(pos, m.width, m.height, vp);
    g.titleRect = QRect(g.rect.left(), g.rect.top(), g.rect.width(), vp.titleH);
    g.pinRect = GroupLayout::pinButtonRect(g);

    g.viewHeight = qMax(0, m.height - vp.titleH);
    g.contentHeight = contentHeightOf(g, m.cols, vp);
    const int maxScroll = qMax(0, g.contentHeight - g.viewHeight);
    g.scroll = qBound(0, g.scroll, maxScroll);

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
            const QPoint p(g.rect.left() + vp.pad + (i % m.cols) * vp.cellW,
                           g.rect.top() + vp.titleH + (i / m.cols) * vp.cellH
                               - g.scroll);
            items[idx].rect = QRect(p, QSize(vp.cellW, vp.cellH));
        }
    }
}

void hideGroup(desktop::Group& g, QVector<desktop::Item>& items) {
    clearGroupItems(g, items);
    g.rect = QRect();
    g.titleRect = QRect();
    g.pinRect = QRect();
    g.viewHeight = 0;
    g.contentHeight = 0;
}
} // namespace

namespace {
// 标题栏控件统一的步进：24px 控件 + 6px 间距。
int controlStep() { return ui::kControlGap + ui::kControlSize; }
} // namespace

QRect GroupLayout::pinButtonRect(const desktop::Group& g) {
    if (g.titleRect.isEmpty()) return QRect();
    const int y = g.titleRect.center().y() - ui::kControlSize / 2;
    return QRect(g.titleRect.right() - ui::kControlInset - ui::kControlSize,
                 y, ui::kControlSize, ui::kControlSize);
}

QRect GroupLayout::backgroundButtonRect(const desktop::Group& g) {
    const QRect pin = pinButtonRect(g);
    if (pin.isEmpty()) return QRect();
    return QRect(pin.left() - controlStep(), pin.top(),
                 ui::kControlSize, ui::kControlSize);
}

QRect GroupLayout::refreshButtonRect(const desktop::Group& g) {
    if (!g.refreshable) return QRect();
    const QRect bg = backgroundButtonRect(g);
    if (bg.isEmpty()) return QRect();
    return QRect(bg.left() - controlStep(), bg.top(),
                 ui::kControlSize, ui::kControlSize);
}

QRect GroupLayout::mediaButtonRect(const desktop::Group& g, int index) {
    // 仅音乐分组显示三个控制按钮：从右到左 下一首 / 播放暂停 / 上一首。
    if (g.spec.sourceId != QLatin1String("music") || index < 0 || index > 2)
        return QRect();
    QRect anchor = refreshButtonRect(g);
    if (anchor.isEmpty()) anchor = backgroundButtonRect(g);
    if (anchor.isEmpty()) return QRect();
    for (int i = 0; i < 2 - index; ++i)
        anchor.translate(-controlStep(), 0);
    return anchor;
}

QRect GroupLayout::foldButtonRect(const desktop::Group& g) {
    QRect anchor = mediaButtonRect(g, 0);   // 音乐组：上一首之后
    if (anchor.isEmpty()) anchor = refreshButtonRect(g);
    if (anchor.isEmpty()) anchor = backgroundButtonRect(g);
    if (anchor.isEmpty()) return QRect();
    anchor.translate(-controlStep(), 0);
    return anchor;
}

int GroupLayout::resizeHandleAt(const desktop::Group& g, const QPoint& pos) {
    if (g.rect.isEmpty() || !g.rect.contains(pos)) return NoHandle;
    const int m = desktop::kResizeMargin;
    const bool nearLeft   = pos.x() - g.rect.left() <= m;
    const bool nearRight  = g.rect.right() - pos.x() <= m;
    const bool nearTop    = pos.y() - g.rect.top() <= m;
    const bool nearBottom = g.rect.bottom() - pos.y() <= m;
    // 四个角优先：上边缘只在两个角生效，标题栏中部仍用于拖动分组。
    if (nearTop && nearLeft)  return HandleTopLeft;
    if (nearTop && nearRight) return HandleTopRight;
    if (nearBottom && nearLeft)  return HandleBottomLeft;
    if (nearBottom && nearRight) return HandleBottomRight;
    if (nearLeft)  return HandleLeft;
    if (nearRight) return HandleRight;
    if (nearBottom) return HandleBottom;
    return NoHandle;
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
        // 音乐分组：曲目行下方再留一行显示当前歌词
        if (g.spec.sourceId == QLatin1String("music") && !g.collapsed && n > 0) {
            m.height += vp.rowH;
        }
    } else {
        m.cols = qMin(vp.maxCols, qMax(1, n));
        m.width = qMin(qMax(vp.cellW, vp.size.width() - 2 * vp.margin),
                       m.cols * vp.cellW + 2 * vp.pad);
        // 自动高度封顶 kMaxAutoRows 行，超出靠滚动
        const int allRows = g.collapsed ? 0 : (n + m.cols - 1) / m.cols;
        const int shownRows = qMin(allRows, desktop::kMaxAutoRows);
        m.height = vp.titleH + shownRows * vp.cellH + (shownRows ? vp.pad : 0);

        // 空但要求可见的分组（新建的自定义分组）：给一块最小投放区，
        // 否则只有标题栏、用户没有可以拖入文件的地方。
        if (n == 0 && g.spec.showEmpty && !g.collapsed) {
            m.width = qMin(desktop::kGroupMinW,
                           qMax(vp.cellW, vp.size.width() - 2 * vp.margin));
            m.height = vp.titleH + vp.cellH + vp.pad;
        }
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

void GroupLayout::layoutOne(desktop::Group& g,
                            QVector<desktop::Item>& items,
                            const QHash<QString, QPoint>& positions,
                            const Viewport& vp) {
    if (g.items.isEmpty() && !g.spec.showEmpty) {
        hideGroup(g, items);
        return;
    }

    const Metrics m = metricsFor(g, vp);
    const auto saved = positions.constFind(g.spec.id);
    QPoint pos = vp.margin > 0 ? QPoint(vp.margin, vp.margin) : QPoint(0, 0);
    if (saved != positions.constEnd()) pos = saved.value();
    else if (!g.rect.isEmpty()) pos = g.rect.topLeft();

    applyLayout(g, items, pos, m, vp);
}

void GroupLayout::layout(QVector<desktop::Group>& groups,
                         QVector<desktop::Item>& items,
                         const QHash<QString, QPoint>& positions,
                         const Viewport& vp) {
    // 先作废旧坐标：折叠分组不会重新排布图标，若保留上次的 rect，
    // 绘制层仍会在原位画出图标，表现为"折叠了但没收缩"。
    for (desktop::Item& it : items) it.rect = QRect();

    QVector<QRect> occupied;
    QVector<int> pending;

    // 1) 已有保存位置的分组：严格原样还原，不避让、不自动重排。
    //    这就是"无序自由布局"：缩放/增删条目都不会把别的分组挤走。
    for (int i = 0; i < groups.size(); ++i) {
        desktop::Group& g = groups[i];
        if (g.items.isEmpty() && !g.spec.showEmpty) {
            hideGroup(g, items);
            continue;
        }
        const auto saved = positions.constFind(g.spec.id);
        if (saved == positions.constEnd()) {
            pending.append(i);   // 首次出现，下面统一找空位
            continue;
        }
        const Metrics m = metricsFor(g, vp);
        applyLayout(g, items, saved.value(), m, vp);
        occupied << g.rect;
    }

    // 2) 只有从没保存过位置的分组才扫描空闲网格，避免初始堆叠。
    for (int i : pending) {
        desktop::Group& g = groups[i];
        const Metrics m = metricsFor(g, vp);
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
                    applyLayout(g, items, cand.topLeft(), m, vp);
                    found = true;
                    break;
                }
            }
        }
        if (!found) applyLayout(g, items, QPoint(vp.margin, vp.margin), m, vp);
        occupied << g.rect;
    }
}
