#pragma once

#include <QColor>

/**
 * 桌面壳统一视觉令牌（商业软件风格）。
 *
 * 所有卡片、按钮、文字与层级反馈都从这里取值，避免每个绘制点各写一套
 * 透明度/圆角/间距，保证换肤或调色时只改一处。
 */
namespace ui {

// ---------------------------------------------------------------- 尺寸（8px 栅格）
constexpr int kCardRadius    = 16;
constexpr int kHeaderHeight  = 40;
constexpr int kCardPadding   = 16;
constexpr int kCardGap       = 20;
constexpr int kCellWidth     = 112;
constexpr int kCellHeight    = 124;
constexpr int kIconSize      = 64;
constexpr int kLabelHeight   = 36;
constexpr int kListRowHeight = 36;
constexpr int kListGroupWidth = 480;

constexpr int kControlSize   = 24;
constexpr int kControlGap    = 6;
constexpr int kControlInset  = 14;

inline QColor alpha(const QColor& c, int a) {
    QColor out = c;
    out.setAlpha(a);
    return out;
}

// 卡片表面：上浅下深，克制的中性蓝灰，不用纯黑，避免壁纸上显得脏。
inline QColor surfaceTop()    { return QColor(38, 45, 61, 220); }
inline QColor surfaceBottom() { return QColor(17, 22, 34, 232); }
inline QColor cardStroke()    { return QColor(255, 255, 255, 26); }
inline QColor cardHighlight() { return QColor(255, 255, 255, 54); }
inline QColor backdropScrim() { return QColor(8, 12, 20, 132); }

inline QColor textPrimary()   { return QColor(246, 249, 254); }
inline QColor textSecondary() { return QColor(168, 179, 198); }
inline QColor textMuted()     { return QColor(126, 138, 158); }

inline QColor controlIdle()   { return QColor(255, 255, 255, 16); }
inline QColor controlHover()  { return QColor(255, 255, 255, 34); }
inline QColor controlActive() { return QColor(255, 255, 255, 52); }

inline QColor rowStripe()     { return QColor(255, 255, 255, 7); }
inline QColor rowHover()      { return QColor(255, 255, 255, 24); }
inline QColor rowSelected()   { return QColor(255, 255, 255, 52); }
inline QColor divider()       { return QColor(255, 255, 255, 14); }

inline QColor shadowOuter()   { return QColor(0, 0, 0, 58); }
inline QColor shadowInner()   { return QColor(0, 0, 0, 34); }

} // namespace ui
