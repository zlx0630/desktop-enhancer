// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowEdges.h"

using namespace KWin;
using namespace std::chrono_literals;

int main() {
    // 1. 输入真实双屏测试中的各段位置，托盘先到时也要留出任务栏与时钟。
    const Rect band(6, 30, 1268, 13);
    QList<Rect> sections{{1145, 3, 130, 34}, {43, 3, 247, 34}, {537, 3, 139, 34},
                         {5, 3, 34, 34}, {684, 3, 105, 34}};
    const Rect left(294, 30, 239, 13), right(793, 30, 348, 13);
    if (WindowEdges::shoulders(band, sections) != QList<Rect>{left, right})
        qFatal("顶栏空隙与玻璃段重叠");
    if (!WindowEdges::shoulders(band, {sections.first()}).isEmpty())
        qFatal("未收到完整面板时应保持原样");

    // 2. 消息岛向左展开，窄缝先降低高度再消失，副屏位置不影响右侧。
    sections[2] = Rect(361, 3, 315, 34);
    if (WindowEdges::shoulders(band, sections) != QList<Rect>{Rect(294, 38, 63, 5), right})
        qFatal("可用宽度变窄后上沿未降低");
    sections[2] = Rect(302, 3, 374, 34);
    if (WindowEdges::shoulders(band, sections) != QList<Rect>{right})
        qFatal("消息岛展开时左侧仍有残留");
    const QPoint origin(-1280, 240);
    for (auto &part : sections) part = part.translated(origin);
    if (WindowEdges::shoulders(band.translated(origin), sections) != QList<Rect>{right.translated(origin)})
        qFatal("错位屏幕的弧线发生偏移");

    // 3. 换窗中断时以当前颜色接续，系统禁用动画时不请求中间帧。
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

    // 4. 副屏局部损伤只补齐同一段的两层页边，应用末行和页边外侧不触发补画。
    const Rect page(-2554, 1594, 2548, 6);
    if (WindowEdges::pageClip(page, Rect(-456, 1596, 48, 1)) != Rect(-456, 1594, 48, 6)
        || WindowEdges::pageClip(page, Rect(-20, 1599, 36, 4)) != Rect(-20, 1594, 14, 6)
        || WindowEdges::pageClip(page, Rect(-2560, 0, 2560, 1600)) != page
        || !WindowEdges::pageClip(page, Rect(-2554, 1593, 2548, 1)).isEmpty()
        || !WindowEdges::pageClip(page, Rect(-6, 1594, 6, 6)).isEmpty())
        qFatal("局部重绘误扩展或漏掉页边");

    // 5. 托盘仅占用同屏两块玻璃的空隙。连续换页在当前帧掉头，靠边时避开圆角。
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

    // 6. 两块屏幕的顶栏高度不同，切换时仍以各自窗口上沿为准。浮窗、分屏和跨屏不延展。
    const Rect panel(0, 0, 1280, 40), app(6, 46, 1268, 748);
    const Rect second(-1280, 240, 1280, 34), other(-1274, 280, 1268, 754);
    if (WindowEdges::headerBand(app, panel) != Rect(6, 33, 1268, 13)
        || WindowEdges::headerBand(other, second) != Rect(-1274, 269, 1268, 11)
        || !WindowEdges::headerBand(app.translated(0, 5), panel).isEmpty()
        || !WindowEdges::headerBand(Rect(6, 46, 631, 748), panel).isEmpty()
        || !WindowEdges::headerBand(app.translated(-1280, 0), panel).isEmpty())
        qFatal("切换时上沿与本屏窗口不匹配");

    // 7. 横滑中途同时显示两边的上沿，保留桌面间隙，不得从其他输出补齐。
    WindowEdges::Pass pass;
    const Rect strip(6, 33, 1268, 13);
    pass.includeSlide(strip, -600, Rect(0, 0, 1280, 800));
    pass.includeSlide(strip, 725, Rect(1280, 0, 1280, 800));
    if (pass.header != strip || pass.slideClip != Region(Rect(6, 33, 668, 13)))
        qFatal("滑出窗口的可见宽度错误，或误用了另一屏的内容");
    pass.includeSlide(strip, 725, Rect(0, 0, 1280, 800));
    if (pass.slideClip != (Region(Rect(6, 33, 668, 13)) + Rect(731, 33, 543, 13)))
        qFatal("滑入窗口未与滑出窗口同时显示，或覆盖了桌面间隙");
}
