#pragma once

#include <QQuickItem>
#include <QQuickWindow>

namespace GlassText {
// 与 ink.frag 的矩形容量一致。只传可见标签，不读文字内容。
constexpr int maxAreas = 160;

/**
 * 收集窗口内可见的原生文字范围。使用实际字形包围盒，避免靠左的标题取到整列右侧的背景。
 * @param item 当前可见子树的根
 * @param clip 祖先裁剪区，窗口逻辑坐标
 * @param areas 按左、上、右、下存储的矩形，右下界不包含在内
 */
inline void collect(QQuickItem *item, QRectF clip, QList<int> &areas) {
    // 1. 滚动容器只保留可见的部分，忽略隐藏的月份和未展开的列表。
    if (!item->isVisible() || item->opacity() <= 0 || areas.size() >= 4 * maxAreas) return;
    if (item->clip()) {
        clip &= item->mapRectToScene(item->clipRect());
        if (clip.isEmpty()) return;
    }
    // 2. 每个标签和系统符号只给出一个范围，保留字形边缘的亚像素与 CJK 回退字形右侧余量。
    const bool isText = item->inherits("QQuickText") || item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
    const bool isIcon = item->inherits("Icon") && item->window() && item->window()->visibility() != QWindow::FullScreen;
    if (isText || isIcon) {
        QRectF local = item->boundingRect();
        if (!item->clip() && item->inherits("QQuickText")) {
            const qreal contentW = item->property("contentWidth").toReal();
            const qreal contentH = item->property("contentHeight").toReal();
            if (contentW > local.width()) local.setWidth(contentW);
            if (contentH > local.height()) local.setHeight(contentH);
        }
        const QRectF raw = item->mapRectToScene(local);
        const QRectF padded = isText ? raw.adjusted(-2, -2, 6, 2) : raw.adjusted(-1, -1, 1, 1);
        const auto box = padded & clip;
        if (box.width() >= 1 && box.height() >= 1) {
            const auto rect = box.toAlignedRect();
            areas << rect.x() << rect.y() << rect.x() + rect.width() << rect.y() + rect.height();
        }
        return;
    }
    for (auto *child : item->childItems()) {
        if (areas.size() >= 4 * maxAreas) break;
        collect(child, clip, areas);
    }
}

inline QList<int> layout(QQuickWindow *window) {
    QList<int> areas;
    if (window->contentItem()) collect(window->contentItem(), QRectF(QPointF(), window->size()), areas);
    return areas;
}
}
