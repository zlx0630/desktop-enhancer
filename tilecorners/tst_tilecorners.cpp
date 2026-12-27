// SPDX-License-Identifier: GPL-3.0-or-later
#include "TileCorners.h"
#include <cassert>
#include <initializer_list>

int main()
{
    using namespace ShapeCorners::TileCorners;
    using namespace std::chrono_literals;
    const auto radii = [](unsigned mask, float radius, float scale) {
        Transition state;
        state.retarget({mask}, {}, 0ms);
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
    assert(state.retarget({TopRight | BottomRight}, t, 136ms) == (TopRight | BottomRight));
    assert(state.radii(12, 1) == QVector4D(12, 12, 12, 12));
    assert(!state.retarget({TopRight | BottomRight}, t + 50ms, 136ms));
    assert(state.update(t + 68ms) == (TopRight | BottomRight));
    assert(state.radii(12, 1) == QVector4D(12, 8, 12, 8));
    assert(state.radii(12, 1.5F) == QVector4D(18, 12, 18, 12));
    assert(!state.update(t + 136ms) && !state.running());
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 4));
    // 4. 单角反向不改变其他角，系统关闭动画时落到目标并停止请求帧。
    assert(state.retarget({TopRight}, t + 140ms, 136ms) == BottomRight);
    assert(state.retarget({TopRight | BottomRight}, t + 208ms, 136ms) == BottomRight);
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 8));
    assert(state.update(t + 276ms) == BottomRight);
    assert(state.radii(12, 1) == QVector4D(12, 4, 12, 6));
    assert(state.retarget({TopRight | BottomRight}, t + 280ms, 0ms) == BottomRight);
    assert(!state.running() && state.radii(12, 1) == QVector4D(12, 4, 12, 4));
    assert(state.retarget({}, t + 281ms, 0ms) == (TopRight | BottomRight));
    assert(!state.running() && state.radii(12, 1) == QVector4D(12, 12, 12, 12));

    // 5. 四个角独立识别不等宽、不等高的十字。先收到对角窗也不影响判断。
    const auto layout = [](const QRectF &frame, std::initializer_list<QRectF> others) {
        Neighbors neighbors;
        for (const auto &other : others) neighbors.add(frame, other);
        return neighbors.layout();
    };
    const QRectF bottomLeft(12, 817, 1259, 771);
    const QRectF narrowTop(1277, 50, 703, 761);
    const QRectF narrowBottom(1277, 817, 703, 771);
    const auto cross = layout(topLeft, {narrowBottom, narrowTop, bottomLeft});
    assert(cross.crosses == BottomRight && !cross.tees);
    assert(layout(narrowTop, {bottomLeft, topLeft, narrowBottom}).crosses == BottomLeft);
    assert(layout(bottomLeft, {narrowBottom, topLeft, narrowTop}).crosses == TopRight);
    assert(layout(narrowBottom, {bottomLeft, topLeft, narrowTop}).crosses == TopLeft);
    state.retarget(cross, t, 0ms);
    assert(state.radii(12, 1) == QVector4D(12, 4, 4, 20));
    assert(state.radii(12, 1.25F) == QVector4D(15, 5, 5, 25));
    assert(state.radii(12, 1.5F) == QVector4D(18, 6, 6, 30));
    assert(state.radii(3, 1) == QVector4D(3, 3, 3, 3));
    assert(state.radii(0, 1).isNull());
    assert(state.radii(18, 1).w() == 20);
    assert(state.radii(32, 1) == QVector4D(32, 4, 4, 20));

    // 6. 横竖 T 形只有两扇短窗的端点放大，整条长边的两端仍为普通内角。
    const QRectF top(12, 50, 2524, 761);
    const auto tee = layout(topLeft, {bottomLeft, right});
    assert(tee.tees == BottomRight && !tee.crosses);
    assert(layout(topRight, {left, bottomRight}).tees == BottomLeft);
    assert(layout(bottomRight, {topRight, left}).tees == TopLeft);
    assert(layout(bottomLeft, {bottomRight, top}).tees == TopRight);
    assert(layout(bottomRight, {bottomLeft, top}).tees == TopLeft);
    assert(layout(left, {topRight, bottomRight}) == (Layout{TopRight | BottomRight}));
    assert(layout(top, {bottomLeft, bottomRight}) == (Layout{BottomLeft | BottomRight}));

    // 7. 只有三格、缝宽错位或对角窗未贴齐都不放大。允许 2 像素舍入及零间距。
    const auto elbow = layout(topLeft, {topRight, bottomLeft});
    assert(elbow == (Layout{TopRight | BottomLeft | BottomRight}));
    assert(layout(topLeft, {topRight, bottomLeft, bottomRight.translated(3, 0)}) == elbow);
    assert(layout(topLeft, {topRight, bottomLeft, bottomRight.translated(0, -3)}) == elbow);
    assert(layout(topLeft, {topRight, bottomLeft, bottomRight.translated(2, -1.5)}) == cross);
    assert(layout(topLeft, {topRight.translated(-6, 0), bottomLeft.translated(0, -6),
                            bottomRight.translated(-6, -6)}) == cross);
    assert(layout(topLeft, {topRight.translated(-6, 0), bottomLeft.translated(0, -6)}) == elbow);
    const QRectF scaledTop(0, 0, 460, 331.2);
    const QRectF scaledBottom(0, 330, 460, 331.2);
    assert(layout(scaledTop, {scaledTop.translated(460, 0), scaledBottom,
                              scaledBottom.translated(460, 0)}) == cross);
    assert(layout(scaledTop, {scaledTop.translated(460, 0), scaledBottom}) == elbow);
    assert(layout(scaledTop, {scaledBottom.translated(0, -1)}).edges == 0);

    // 8. 分隔线掩码不变时，十字、T 形和普通内角之间仍要重绘交点，折返无跳变。
    assert(state.retarget(tee, t, 136ms) == BottomRight);
    assert(state.update(t + 68ms) == BottomRight && state.radii(12, 1).w() == 18);
    assert(!state.update(t + 136ms) && state.radii(12, 1).w() == 16);
    assert(state.radii(32, 1) == QVector4D(32, 4, 4, 16));
    assert(state.retarget(elbow, t + 140ms, 136ms) == BottomRight);
    assert(!state.retarget(elbow, t + 160ms, 136ms));
    assert(state.retarget(cross, t + 208ms, 136ms) == BottomRight);
    assert(state.radii(12, 1).w() == 10);
    assert(state.retarget(cross, t + 220ms, 0ms) == BottomRight);
    assert(!state.running() && state.radii(12, 1).w() == 20);

    // 9. 两侧发光区间对齐，T 形切换只传给目标分区。对角、分离、重叠均不传递。
    const auto vertical = sharedEdge(left, bottomRight);
    assert(vertical == (Contact{Right, 767, 1538, 6}));
    assert(vertical.strip(left) == QRectF(1268, 817, 3, 771));
    const auto other = sharedEdge(bottomRight, left);
    assert(other == (Contact{Left, 0, 771, 6}));
    assert(other.strip(bottomRight) == QRectF(1277, 817, 3, 771));
    assert(sharedEdge(topRight, bottomRight).strip(topRight) == QRectF(1277, 808, 1259, 3));
    assert(sharedEdge(bottomRight, topRight).strip(bottomRight) == QRectF(1277, 817, 1259, 3));
    assert(!sharedEdge(topLeft, bottomRight).valid());
    assert(!sharedEdge(left, right.translated(5, 0)).valid());
    assert(!sharedEdge(left, right.translated(-9, 0)).valid());
    assert(sharedEdge(scaledTop, scaledBottom).side == Bottom);
    Seams seams;
    seams.add(vertical);
    seams.add(sharedEdge(left, topRight));
    assert(seams.start.isNull() && seams.end == QVector4D(0, 1538, 0, 0));

    // 10. 从 40 像素靠近到 24、6 像素时两边同步收拢，拖走或松手后平滑恢复。
    const auto drag = [](const QRectF &a, const QRectF &b) {
        Layout result;
        approach(result.proximity, a, sharedEdge(a, b, approachDistance));
        return result;
    };
    const auto midway = right.translated(18, 0);
    assert(drag(left, right.translated(34, 0)) == Layout{});
    assert(drag(left, midway).proximity == QVector4D(0, .5, 0, .5));
    assert(drag(midway, left).proximity == QVector4D(.5, 0, .5, 0));
    assert(drag(left, topRight).proximity == QVector4D(0, 1, 0, 0));
    assert(drag(left, right.translated(0, 20)).proximity == QVector4D(0, .5, 0, 1));
    assert(drag(bottomRight, topRight).proximity == QVector4D(1, 1, 0, 0));
    assert(drag(topRight, bottomRight).proximity == QVector4D(0, 0, 1, 1));
    assert(drag(left, right.translated(-9, 0)) == Layout{});
    Transition moving;
    assert(moving.retarget(drag(left, midway), t, 136ms) == (TopRight | BottomRight));
    assert(moving.radii(12, 1) == QVector4D(12, 8, 12, 8) && !moving.running());
    assert(moving.retarget(drag(left, right), t + 1ms, 136ms) == (TopRight | BottomRight));
    assert(moving.radii(12, 1) == QVector4D(12, 4, 12, 4));
    assert(moving.retarget({}, t + 2ms, 136ms) == (TopRight | BottomRight));
    assert(moving.update(t + 70ms) == (TopRight | BottomRight));
    assert(moving.radii(12, 1) == QVector4D(12, 8, 12, 8));
    assert(!moving.update(t + 138ms) && !moving.running());
    assert(moving.radii(12, 1) == QVector4D(12, 12, 12, 12));
    auto crossing = cross;
    crossing.proximity = QVector4D(0, 1, 0, 1);
    moving.retarget(crossing, t, 0ms);
    assert(moving.radii(12, 1) == QVector4D(12, 4, 4, 20));
}
