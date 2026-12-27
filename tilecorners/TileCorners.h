// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QRectF>
#include <QVector4D>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace ShapeCorners::TileCorners
{
    /// 每位表示一个贴着邻窗的角，按顶边到底边、每行从左到右排列。
    enum Corner : unsigned {
        TopLeft = 1, TopRight = 2, BottomLeft = 4, BottomRight = 8
    };

    /// 同一分隔缝的两端容许分数缩放产生的舍入误差，单位为逻辑像素。
    constexpr qreal tolerance = 2.0;
    /// 默认 12 像素外角对应 20 像素十字、16 像素 T 形，继续加大外角不再扩大交点裁切。
    constexpr int junctionRadiusLimit = 20;
    constexpr int teeRadiusLimit = 16;
    constexpr int seamRadius = 4;

    // 无缝分屏在两端分别按设备像素取整，125% 下相邻边可能重叠 1.2 个逻辑像素。
    inline bool isGap(qreal gap) { return gap >= -tolerance && gap <= 8.0 + tolerance; }

    /**
     * 按左右上下排列，对应着色器四个分量。接缝位置使用各自窗口的逻辑坐标。
     */
    enum Side : int { Left, Right, Top, Bottom };

    /**
     * 浮窗拖动至相距 40 个逻辑像素内开始响应。
     */
    constexpr qreal approachDistance = 40.0;

    struct Contact {
        /**
         * 边序号、公共区间起止及间距。空区间表示没有公共边。
         */
        int side = Left;
        float start = 0, end = 0;
        qreal gap = 0;
        bool operator==(const Contact &) const = default;
        /// @return 是否有可绘制的公共区间
        bool valid() const { return end > start; }

        /**
         * @param frame 窗口在屏幕上的逻辑坐标
         * @return 共同边内侧三个逻辑像素的重绘区，空边无需重绘
         */
        QRectF strip(const QRectF &frame) const
        {
            if (!valid()) return {};
            if (side < Top) {
                return {side == Left ? frame.left() : frame.right() - 3, frame.top() + start, 3, end - start};
            }
            return {frame.left() + start, side == Top ? frame.top() : frame.bottom() - 3, end - start, 3};
        }
    };

    /**
     * @param a 本窗
     * @param b 同屏邻窗
     * @param limit 两条边的最大间距，单位为逻辑像素
     * @return 本窗朝向邻窗的公共边，排除仅在角尖接触或大面积重叠的窗口
     */
    inline Contact sharedEdge(const QRectF &a, const QRectF &b, qreal limit = 8.0 + tolerance)
    {
        // 1. 只在边的投影真正重叠时判断垂直于它的间距，避免对角窗也被点亮。
        const qreal gaps[] = {a.left() - b.right(), b.left() - a.right(), a.top() - b.bottom(), b.top() - a.bottom()};
        for (int side = Left; side <= Bottom; ++side) {
            if (gaps[side] < -tolerance || gaps[side] > limit) continue;
            const qreal origin = side < Top ? a.top() : a.left();
            const qreal from = std::max(origin, side < Top ? b.top() : b.left());
            const qreal to = side < Top ? std::min(a.bottom(), b.bottom()) : std::min(a.right(), b.right());
            // 2. 保留两扇窗实际重合的区间，T 形焦点切换时只亮起相对的那半截。
            if (to - from > tolerance) return {side, float(from - origin), float(to - origin), gaps[side]};
        }
        return {};
    }

    /**
     * 每边保存公共区间的两端。长窗邻接多个连续分区时合并小缝，空缺的大段不补光。
     */
    struct Seams {
        QVector4D start, end;
        bool operator==(const Seams &) const = default;

        /**
         * @param edge 当前窗口朝向一扇平铺邻窗的边，非相邻窗口可传空边
         */
        void add(Contact edge)
        {
            if (!edge.valid()) return;
            // 在同一条边上遇到不连续的分区时优先保留较长段，不让空白区域产生假接缝。
            const int i = edge.side;
            if (end[i] > 0 && edge.start <= end[i] + 8 + tolerance && start[i] <= edge.end + 8 + tolerance) {
                start[i] = std::min(start[i], edge.start);
                end[i] = std::max(end[i], edge.end);
            } else if (edge.end - edge.start > end[i] - start[i] ||
                       (edge.end - edge.start == end[i] - start[i] && edge.start < start[i])) {
                start[i] = edge.start;
                end[i] = edge.end;
            }
        }
    };

    /**
     * 拖动时按四个角到公共边的距离收拢，原生分屏的交点始终优先。
     * @param amount 四角现有的收拢比例，遇到多个邻窗取较强者
     * @param frame 本窗的逻辑坐标
     * @param edge 拖动中的公共边，空边不改变已有结果
     */
    inline void approach(QVector4D &amount, const QRectF &frame, Contact edge)
    {
        if (!edge.valid()) return;
        // 1. 正向距离从 40 到 8 像素平滑收拢，接近吸附时不改变窗口位置。
        const auto smooth = [](qreal t) {
            t = std::clamp(t, 0.0, 1.0);
            return float(t * t * (3 - 2 * t));
        };
        const float weight = smooth((approachDistance - edge.gap) / (approachDistance - 8))
                           * smooth((edge.end - edge.start) / approachDistance);
        // 2. 错位的两窗只响应靠近公共区间的端点，沿边拖动时连续衰减。
        const int first = edge.side < Top ? edge.side : (edge.side - Top) * 2;
        const int last = first + (edge.side < Top ? 2 : 1);
        const qreal length = edge.side < Top ? frame.height() : frame.width();
        amount[first] = std::max(amount[first], weight * smooth(1 - edge.start / approachDistance));
        amount[last] = std::max(amount[last], weight * smooth(1 - (length - edge.end) / approachDistance));
    }

    /**
     * 计算当前分区朝向相邻分区的角，只记录分隔缝真正到达的端点。
     * @param a 当前窗口的逻辑坐标
     * @param b 同屏可见的其他平铺窗口，允许跨行、跨列和非等宽布局
     * @return 两窗口不相邻或只有对角接触时返回零
     */
    inline unsigned adjacent(const QRectF &a, const QRectF &b)
    {
        // 1. 兼容无缝快捷平铺与 4～8 像素分区留白，边缘最多有 2 像素舍入误差。
        const auto reaches = [](qreal first, qreal last, qreal point) {
            return first - tolerance <= point && point <= last + tolerance;
        };

        // 2. 只接近一半边缘的邻窗不影响另一端，例如左一右二时移除右下窗口。
        unsigned corners = 0;
        if (std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top()) > tolerance) {
            const bool left = isGap(a.left() - b.right());
            if (left || isGap(b.left() - a.right())) {
                if (reaches(b.top(), b.bottom(), a.top())) corners |= left ? TopLeft : TopRight;
                if (reaches(b.top(), b.bottom(), a.bottom())) corners |= left ? BottomLeft : BottomRight;
            }
        }
        if (std::min(a.right(), b.right()) - std::max(a.left(), b.left()) > tolerance) {
            const bool above = isGap(a.top() - b.bottom());
            if (above || isGap(b.top() - a.bottom())) {
                if (reaches(b.left(), b.right(), a.left())) corners |= above ? TopLeft : BottomLeft;
                if (reaches(b.left(), b.right(), a.right())) corners |= above ? TopRight : BottomRight;
            }
        }
        return corners;
    }

    /// 每扇窗口的相邻角及其中实际形成 T 形、十字的角。
    struct Layout {
        unsigned edges = 0, tees = 0, crosses = 0;
        /**
         * 拖动中的浮窗及邻窗各自的四角收拢比例，松手后归零。
         */
        QVector4D proximity{};
        bool operator==(const Layout &) const = default;
    };

    /// 每次布局变化只扫描一遍同屏邻窗，四个角各保留两侧接缝与对角窗的位置。
    class Neighbors
    {
        static constexpr qreal missing = -tolerance - 1;
        struct Joint {
            qreal xGap = missing, yGap = missing;
            qreal xOverhang = 0, yOverhang = 0;
            QPointF diagonal{missing, missing};
        };
        std::array<Joint, 4> joints;
        unsigned edges = 0;

    public:
        /**
         * 将每个待检查的角看作右下角，分别记录对齐、跨过交点和对角相邻的窗口。
         * @param a 本窗，所有 add 调用使用同一窗口
         * @param b 同屏可见的另一扇平铺窗口
         */
        void add(const QRectF &a, const QRectF &b)
        {
            // 1. 沿用普通分隔线的重叠判断。对角窗不一定有公共边，仍要记录其位置。
            const unsigned touching = adjacent(a, b);
            edges |= touching;
            for (int i = 0; i < 4; ++i) {
                auto &joint = joints[i];
                const qreal dx = i & 1 ? b.left() - a.right() : a.left() - b.right();
                const qreal dy = i & 2 ? b.top() - a.bottom() : a.top() - b.bottom();
                if (isGap(dx) && isGap(dy)) joint.diagonal = {dx, dy};
                if (!(touching & (1U << i))) continue;

                // 2. 对齐的短边决定缝宽，长边必须覆盖相邻两窗才会形成 T 形。
                if (isGap(dx)) {
                    const qreal extra = i & 2 ? b.bottom() - a.bottom() : a.top() - b.top();
                    if (std::abs(extra) <= tolerance) joint.xGap = dx;
                    else joint.yOverhang = std::max(joint.yOverhang, extra);
                }
                if (isGap(dy)) {
                    const qreal extra = i & 1 ? b.right() - a.right() : a.left() - b.left();
                    if (std::abs(extra) <= tolerance) joint.yGap = dy;
                    else joint.xOverhang = std::max(joint.xOverhang, extra);
                }
            }
        }

        /// @return 仅对角窗与两条接缝都对齐时展开十字，移走一扇留下的 L 形恢复普通内角。
        Layout layout() const
        {
            Layout result{edges};
            for (int i = 0; i < 4; ++i) {
                const auto &j = joints[i];
                if (j.xGap != missing && j.yGap != missing && j.diagonal.x() != missing
                    && std::abs(j.diagonal.x() - j.xGap) <= tolerance
                    && std::abs(j.diagonal.y() - j.yGap) <= tolerance) {
                    result.crosses |= 1U << i;
                } else if ((j.xGap != missing && j.xOverhang > j.xGap + tolerance)
                           || (j.yGap != missing && j.yOverhang > j.yGap + tolerance)) {
                    result.tees |= 1U << i;
                }
            }
            return result;
        }
    };

    /// 普通内角的收拢量和交点展开量分别插值，外角大于交点时也能平滑过渡。
    class Transition
    {
    public:
        using Clock = std::chrono::steady_clock;
        using Milliseconds = std::chrono::milliseconds;

        /// @return 当前需要使用内角的端点。
        Layout target() const { return mask; }

        /// @return 仅在过渡期间请求后续重绘。
        bool running() const { return duration.count() > 0; }

        /**
         * 更新相邻端点，反向时从同一时刻的当前值重新出发。
         * @param next 目标端点集合
         * @param now 当前单调时钟时间
         * @param length 已按系统倍率换算的时长，零表示立即应用
         * @return 需要请求首帧的端点，目标不变时不会反复启动
         */
        unsigned retarget(Layout next, Clock::time_point now, Milliseconds length)
        {
            // 1. 合并重复布局事件，保留中途关闭动画时的最后一次重绘。
            if (next == mask && (!running() || length.count() > 0)) return 0;
            if (running()) update(now);
            const unsigned changed = (mask.edges ^ next.edges) | (mask.tees ^ next.tees) | (mask.crosses ^ next.crosses);
            const auto previous = mask.proximity;
            mask = next;
            // 2. 重定向时仍在过渡的角可能与新变化的端点不同。
            start = current;
            started = now;
            damage = 0;
            unsigned moved = 0;
            for (int i = 0; i < 4; ++i) {
                const unsigned bit = 1U << i;
                end[i].inner = (next.edges & bit) ? 1.0F : next.proximity[i];
                if (next.crosses & bit) end[i].extra = junctionRadiusLimit - seamRadius;
                else if (next.tees & bit) end[i].extra = teeRadiusLimit - seamRadius;
                else end[i].extra = 0;
                // 3. 连续移动时直接跟随距离，避免高刷屏每帧重启动画。松手时从当前值回落。
                if (previous[i] != next.proximity[i]) moved |= bit;
                if (next.proximity[i] > 0 && !(next.edges & bit)) current[i] = start[i] = end[i];
                if (start[i] != end[i]) damage |= bit;
            }
            duration = damage && length.count() > 0 ? length : Milliseconds::zero();
            if (!running()) current = end;
            return damage | changed | moved;
        }

        /**
         * 按实际时间做平滑插值，结束后不再请求重绘。
         * @param now KWin 准备绘制该窗口的时间
         * @return 还需刷新下一帧的端点集合
         */
        unsigned update(Clock::time_point now)
        {
            if (!running()) return 0;
            if (now - started >= duration) {
                duration = Milliseconds::zero();
                current = end;
                return 0;
            }
            const float t = std::chrono::duration<float, std::milli>(now - started).count() / float(duration.count());
            const float progress = t * t * (3.0F - 2.0F * t);
            for (int i = 0; i < 4; ++i) {
                current[i].inner = std::lerp(start[i].inner, end[i].inner, progress);
                current[i].extra = std::lerp(start[i].extra, end[i].extra, progress);
            }
            return damage;
        }

        /**
         * @param outer 原有效半径，禁用时为零
         * @param scale KWin 当前渲染缩放比
         * @return 左上、右上、左下、右下各角的设备像素半径，不放大原有小圆角
         */
        QVector4D radii(float outer, float scale) const
        {
            // 1. 外角从 4 增至 12 时逐步展开交点，超出后仍按各自上限保护角落内容。
            const float inset = std::max(outer - seamRadius, 0.0F);
            const float strength = std::min(inset / (12 - seamRadius), 1.0F);
            // 2. 先在逻辑像素内算出各自半径，最后换算到输出设备的像素。
            QVector4D result;
            for (int i = 0; i < 4; ++i) {
                result[i] = (outer - current[i].inner * inset + current[i].extra * strength) * scale;
            }
            return result;
        }

    private:
        struct Amount {
            float inner = 0, extra = 0;
            bool operator==(const Amount &) const = default;
        };
        Layout mask;
        unsigned damage = 0;
        std::array<Amount, 4> start, current, end;
        Clock::time_point started{};
        Milliseconds duration{};
    };
}
