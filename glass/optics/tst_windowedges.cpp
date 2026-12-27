// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowEdges.h"

using namespace KWin;
using namespace std::chrono_literals;

int main() {
    // 1. 换窗中断时以当前颜色接续，系统禁用动画时不请求中间帧。
    WindowEdges::Stack stack{};
    const auto start = WindowEdges::Clock::now();
    stack.started = start;
    stack.duration = 150ms;
    stack.from[0] = QVector4D(1, 0, 0, 1);
    stack.to[0] = QVector4D(0, 0, 1, 1);
    stack.to[1] = QVector4D(0, 1, 0, 1);
    const auto mid = stack.colors(stack.progress(start + 75ms));
    if (mid[0] != QVector4D(.5, 0, .5, 1) || mid[1].w() != .5f) qFatal("页边没有同步过渡");
    stack.from = mid;
    stack.started = start + 75ms;
    stack.to[1] = {};
    if (stack.colors(stack.progress(stack.started)) != mid) qFatal("连续切换时页边跳色");
    if (stack.colors(stack.progress(start + 225ms)) != stack.to) qFatal("过渡没有按时结束");
    stack.duration = 0ms;
    if (stack.colors(stack.progress(stack.started)) != stack.to) qFatal("未尊重关闭动画设置");

    // 2. 副屏局部损伤只补齐同一段的两层页边，应用末行和页边外侧不触发补画。
    const Rect page(-2554, 1594, 2548, 6);
    if (WindowEdges::pageClip(page, Rect(-456, 1596, 48, 1)) != Rect(-456, 1594, 48, 6)
        || WindowEdges::pageClip(page, Rect(-20, 1599, 36, 4)) != Rect(-20, 1594, 14, 6)
        || WindowEdges::pageClip(page, Rect(-2560, 0, 2560, 1600)) != page
        || !WindowEdges::pageClip(page, Rect(-2554, 1593, 2548, 1)).isEmpty()
        || !WindowEdges::pageClip(page, Rect(-6, 1594, 6, 6)).isEmpty())
        qFatal("局部重绘误扩展或漏掉页边");

    // 3. 托盘仅占用同屏两块玻璃的空隙。连续换页在当前帧掉头，靠边时避开圆角。
    const QList<Rect> tray{{-310, 103, 300, 34}};
    const Rect popup(-420, 150, 410, 440);
    using Link = WindowEdges::TrayLink;
    if (Link::band(-110, popup, tray) != Rect(-138, 137, 56, 13)
        || Link::band(-40, popup, tray) != Rect(-59, 137, 38, 13)
        || Link::band(509, Rect(480, 45, 448, 440), {{489, 3, 466, 34}}) != Rect(500, 37, 32, 8)
        || !Link::band(-22, popup, tray).isEmpty()
        || !Link::band(-110, popup.translated(0, 32), tray).isEmpty()
        || !Link::band(-110, popup.translated(1000, 0), tray).isEmpty())
        qFatal("托盘连接处越过圆角、间隙或输出");
    Link link{1, -190, -110, start, 160ms, {}};
    const auto reversal = start + 80ms;
    if (link.position(reversal) != -120) qFatal("托盘短线和连接不同步");
    link = {1, link.position(reversal), -190, reversal, 160ms, {}};
    if (link.position(reversal) != -120 || link.position(reversal + 160ms) != -190)
        qFatal("托盘中途换向跳动");
    link.duration = 0ms;
    if (link.position(reversal) != -190) qFatal("停用动画仍有位移");
}
