#pragma once

#include <QStyledItemDelegate>

/**
 * 桌面图标绘制器：图标 + 带阴影的文字，透明背景。
 * 文字加描边是为了在任意壁纸（浅色/深色）上都看得清。
 */
class DesktopDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit DesktopDelegate(QObject* parent = nullptr);

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override;
};
