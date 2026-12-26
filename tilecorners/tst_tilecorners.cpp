// SPDX-License-Identifier: GPL-3.0-or-later
#include "TileCorners.h"
#include <cassert>

int main()
{
    using namespace ShapeCorners::TileCorners;
    using namespace std::chrono_literals;
    const auto radii = [](unsigned mask, float radius, float scale) {
        Transition state;
        state.retarget(mask, {}, 0ms);
        return state.radii(radius, scale);
    };
    const QRectF left(12, 50, 1259, 1538);
    const QRectF right(1277, 50, 1259, 1538);
    const QRectF topRight(1277, 50, 1259, 761);
    const QRectF bottomRight(1277, 817, 1259, 771);
    const QRectF topLeft(12, 50, 1259, 761);

    // 1. 左右对分、上下对分、四格与非对称布局分别检查相邻端点。
    assert(radii(adjacent(left, right), 12, 1) == QVector4D(12, 4, 12, 4));
    assert(radii(adjacent(right, left), 12, 1) == QVector4D(4, 12, 4, 12));
    assert(radii(adjacent(topRight, bottomRight), 12, 1) == QVector4D(12, 12, 4, 4));
    assert(radii(adjacent(bottomRight, topRight), 12, 1) == QVector4D(4, 4, 12, 12));
    assert(adjacent(topLeft, bottomRight) == 0);
    assert(adjacent(left, topRight) == TopRight);
    assert(adjacent(left, bottomRight) == BottomRight);
    assert((adjacent(topRight, left) | adjacent(topRight, bottomRight)) == (TopLeft | BottomLeft | BottomRight));

    // 2. 无缝快捷平铺、分数缩放、过宽缝隙和重叠窗口。
    assert(adjacent(left, right.translated(-6, 0)) == (TopRight | BottomRight));
    assert(adjacent(left, right.translated(4, 1.5)) == (TopRight | BottomRight));
    assert(adjacent(left, right.translated(5, 0)) == 0);
    assert(adjacent(left, right.translated(-9, 0)) == 0);
    assert(adjacent(left, left) == 0);
    assert(radii(TopLeft, 12, 1.5F) == QVector4D(6, 18, 18, 18));
    assert(radii(TopLeft, 0, 1).isNull());
    assert(radii(TopLeft, 3, 1) == QVector4D(3, 3, 3, 3));
    assert(radii(0, 12, 1) == QVector4D(12, 12, 12, 12));

    // 3. 端点变化时按时间连续过渡，重复布局事件不重启动画。
    Transition state;
    const auto t = Transition::Clock::time_point{};
    assert(state.retarget(TopRight | BottomRight, t, 136ms) == (TopRight | BottomRight));
    assert(state.radii(12, 1) == QVector4D(12, 12, 12, 12));
    assert(!state.retarget(TopRight | BottomRight, t + 50ms, 136ms));
    assert(state.update(t + 68ms) == (TopRight | BottomRight));
    assert(state.radii(12, 1) == QVector4D(12, 8, 12, 8));
    assert(state.radii(12, 1.5F) == QVector4D(18, 12, 18, 12));
    assert(!state.update(t + 136ms) && !state.running());
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 4));
    // 4. 单角反向不改变其他角，系统关闭动画时落到目标并停止请求帧。
    assert(state.retarget(TopRight, t + 140ms, 136ms) == BottomRight);
    assert(state.retarget(TopRight | BottomRight, t + 208ms, 136ms) == BottomRight);
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 8));
    assert(state.update(t + 276ms) == BottomRight);
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 6));
    assert(state.retarget(TopRight | BottomRight, t + 280ms, 0ms) == BottomRight);
    assert(!state.running() && state.radii(12, 1) == QVector4D(12, 4, 12, 4));
    assert(state.retarget(0, t + 281ms, 0ms) == (TopRight | BottomRight));
    assert(!state.running() && state.radii(12, 1) == QVector4D(12, 12, 12, 12));
}
