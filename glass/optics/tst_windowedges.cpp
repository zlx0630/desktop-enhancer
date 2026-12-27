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
}
