// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QRectF>
#include <QVector4D>
#include <algorithm>
#include <chrono>

namespace ShapeCorners::TileCorners
{
    /// 每位表示一个贴着邻窗的角，按顶边到底边、每行从左到右排列。
    enum Corner : unsigned {
        TopLeft = 1, TopRight = 2, BottomLeft = 4, BottomRight = 8
    };

    /**
     * 计算当前分区朝向相邻分区的角，只缩小分隔缝真正到达的端点。
     * @param a 当前窗口的逻辑坐标
     * @param b 同屏可见的其他平铺窗口，允许跨行、跨列和非等宽布局
     * @return 两窗口不相邻或只有对角接触时返回零
     */
    inline unsigned adjacent(const QRectF &a, const QRectF &b)
    {
        // 1. 兼容无缝快捷平铺与 4～8 像素分区留白，边缘最多有 2 像素舍入误差。
        constexpr qreal tolerance = 2.0;
        const auto near = [](qreal gap) { return gap >= 0 && gap <= 8.0 + tolerance; };
        const auto reaches = [](qreal first, qreal last, qreal point) {
            return first - tolerance <= point && point <= last + tolerance;
        };

        // 2. 只接近一半边缘的邻窗不影响另一端，例如左一右二时移除右下窗口。
        unsigned corners = 0;
        if (std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top()) > tolerance) {
            const bool left = near(a.left() - b.right());
            if (left || near(b.left() - a.right())) {
                if (reaches(b.top(), b.bottom(), a.top())) corners |= left ? TopLeft : TopRight;
                if (reaches(b.top(), b.bottom(), a.bottom())) corners |= left ? BottomLeft : BottomRight;
            }
        }
        if (std::min(a.right(), b.right()) - std::max(a.left(), b.left()) > tolerance) {
            const bool above = near(a.top() - b.bottom());
            if (above || near(b.top() - a.bottom())) {
                if (reaches(b.left(), b.right(), a.left())) corners |= above ? TopLeft : BottomLeft;
                if (reaches(b.left(), b.right(), a.right())) corners |= above ? TopRight : BottomRight;
            }
        }
        return corners;
    }

    /// 按窗口保存每个角向内收拢的比例，焦点动画和缩放变化仍由原特效控制。
    class Transition
    {
    public:
        using Clock = std::chrono::steady_clock;
        using Milliseconds = std::chrono::milliseconds;

        /// @return 当前需要使用内角的端点。
        unsigned target() const { return mask; }

        /// @return 仅在过渡期间请求后续重绘。
        bool running() const { return duration.count() > 0; }

        /**
         * 更新相邻端点，反向时从同一时刻的当前值重新出发。
         * @param next 目标端点集合
         * @param now 当前单调时钟时间
         * @param length 已按系统倍率换算的时长，零表示立即应用
         * @return 需要请求首帧的端点，目标不变时不会反复启动
         */
        unsigned retarget(unsigned next, Clock::time_point now, Milliseconds length)
        {
            // 1. 合并重复布局事件，保留中途关闭动画时的最后一次重绘。
            if (next == mask && (!running() || length.count() > 0)) return 0;
            if (running()) update(now);
            const unsigned changed = mask ^ next;
            mask = next;
            end = QVector4D(bool(mask & TopLeft), bool(mask & TopRight),
                            bool(mask & BottomLeft), bool(mask & BottomRight));
            // 2. 重定向时仍在过渡的角可能与新变化的端点不同。
            start = current;
            started = now;
            damage = 0;
            for (int i = 0; i < 4; ++i) {
                if (start[i] != end[i]) damage |= 1U << i;
            }
            duration = damage && length.count() > 0 ? length : Milliseconds::zero();
            if (!running()) current = end;
            return damage | changed;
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
            const float t = std::chrono::duration<float, std::milli>(now - started).count() / duration.count();
            current = start + (end - start) * (t * t * (3.0F - 2.0F * t));
            return damage;
        }

        /**
         * @param outer 原有效半径，禁用时为零
         * @param scale KWin 当前渲染缩放比
         * @return 左上、右上、左下、右下各角的设备像素半径，不放大原有小圆角
         */
        QVector4D radii(float outer, float scale) const
        {
            return (QVector4D(outer, outer, outer, outer) - current * std::max(outer - 4.0F, 0.0F)) * scale;
        }

    private:
        unsigned mask = 0;
        unsigned damage = 0;
        QVector4D start, current, end;
        Clock::time_point started{};
        Milliseconds duration{};
    };
}
