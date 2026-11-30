#include "desktop_delegate.h"

#include <QPainter>
#include <QTextOption>
#include <QApplication>
#include <QFileIconProvider>

DesktopDelegate::DesktopDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

QSize DesktopDelegate::sizeHint(const QStyleOptionViewItem& option,
                                const QModelIndex& index) const {
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(104, 112);   // 图标 64 + 两行文字 + 间距
}

void DesktopDelegate::paint(QPainter* p, const QStyleOptionViewItem& option,
                            const QModelIndex& index) const {
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);

    const QRect rect = option.rect;

    // 选中/悬停时给一个淡淡的高亮框，避免遮挡壁纸
    if (option.state & QStyle::State_Selected) {
        p->setPen(QPen(QColor(255, 255, 255, 180), 1));
        p->setBrush(QColor(255, 255, 255, 45));
        p->drawRoundedRect(rect.adjusted(2, 2, -2, -2), 6, 6);
    } else if (option.state & QStyle::State_MouseOver) {
        p->setPen(QPen(QColor(255, 255, 255, 110), 1));
        p->setBrush(QColor(255, 255, 255, 25));
        p->drawRoundedRect(rect.adjusted(2, 2, -2, -2), 6, 6);
    }

    // 图标
    const QIcon icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    if (!icon.isNull()) {
        const QPixmap pm = icon.pixmap(QSize(64, 64));
        const QRect iconRect(rect.center().x() - pm.width() / 2,
                             rect.top() + 8, pm.width(), pm.height());
        p->drawPixmap(iconRect, pm);
    }

    // 文字：最多两行，居中，带半透明黑底描边
    const QString text = index.data(Qt::DisplayRole).toString();
    if (!text.isEmpty()) {
        const QRect textRect(rect.left() + 4, rect.top() + 76,
                             rect.width() - 8, 34);
        QTextOption to;
        to.setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        to.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

        QFont font = p->font();
        font.setPixelSize(12);
        p->setFont(font);

        // 描边（多次偏移绘制深色）
        p->setPen(QColor(0, 0, 0, 190));
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                if (dx == 0 && dy == 0) continue;
                p->drawText(textRect.translated(dx, dy), text, to);
            }
        }
        p->setPen(Qt::white);
        p->drawText(textRect, text, to);
    }

    p->restore();
}
