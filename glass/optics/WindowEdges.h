// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <core/rect.h>
#include <effect/effectwindow.h>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QVector4D>
#include <array>
#include <chrono>

namespace KWin {

class RenderViewport;

// 只在已预留的空隙内画轮廓。面板和应用仍使用原来的窗口位置与输入区域。
class WindowEdges final : public QObject {
public:
    WindowEdges();
    struct Layout {
        QPointer<EffectWindow> front;
        // 顶栏由同屏的 Plasma 面板提供实时遮罩，面板销毁时自动失效。
        QPointer<EffectWindow> panel;
        Rect header;
        std::array<QPointer<EffectWindow>, 2> behind;
        // 被关闭的窗口会先清空弱引用，保留原层数才能识别末页消失。
        int depth = 0;
        Rect frame;
        Rect bottom;
        bool operator==(const Layout &) const = default;
    };
    // 页边用图标取色，第四个分量是可见度。切换中再次换窗从当前颜色继续。
    using Pages = std::array<QVector4D, 2>;
    using Clock = std::chrono::steady_clock;
    // 一个输出至多对应一个可见的系统托盘弹窗。坐标使用全局逻辑像素。
    struct TrayLink {
        uint surface = 0;
        qreal from = 0;
        int to = 0;
        Clock::time_point started;
        std::chrono::milliseconds duration{};
        Rect damage;
        qreal position(Clock::time_point now) const;
        static Rect band(int center, const Rect &popup, const QList<Rect> &sections);
    };
    struct Stack {
        Layout layout;
        Pages from;
        Pages to;
        Clock::time_point started;
        std::chrono::milliseconds duration{};
        float progress(Clock::time_point now) const;
        Pages colors(float progress) const;
    };
    struct Pass {
        QPointer<EffectWindow> front;
        // 顶栏由同屏的 Plasma 面板提供实时遮罩，面板销毁时自动失效。
        QPointer<EffectWindow> panel;
        Rect header;
        /** 当前帧是否由 KWin 横向滑动桌面。 */
        bool sliding = false;
        /** 本屏可见的最大化窗口上沿，桌面间隙保持透明。 */
        Region slideClip;
        void includeSlide(const Rect &band, int offset, const Region &clip);
        Rect bottom;
        // 实际需要覆盖的底部区段，完整轮廓仍以 bottom 为准。
        Rect bottomClip;
        // 只统计主合成中的窗口回调，底边本身不依赖这个回调。
        bool frontSeen = false;
        Pages pages;
        float turn = 0;
    };

    Pass prepare(LogicalOutput *screen, const RenderViewport &view, Region &damage, bool sliding);
    int pageCount() const;

    static QList<Rect> shoulders(const Rect &header, QList<Rect> sections);
    static Rect headerBand(const Rect &frame, const Rect &panel);
    static Rect pageClip(const Rect &bottom, const Rect &dirty);

private:
    // 各屏仅保留最前的最大化窗口和后两层，桌面静止时不轮询。
    QHash<LogicalOutput *, Stack> stacks;
    QTimer settle;
    void observe(EffectWindow *window);
    void refresh();
};
}
