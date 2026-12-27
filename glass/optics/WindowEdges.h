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
        QPointer<EffectWindow> panel;
        QPointer<EffectWindow> front;
        std::array<QPointer<EffectWindow>, 2> behind;
        // 被关闭的窗口会先清空弱引用，保留原层数才能识别末页消失。
        int depth = 0;
        Rect frame;
        Rect header;
        Rect bottom;
        bool operator==(const Layout &) const = default;
    };
    // 页边用图标取色，第四个分量是可见度。切换中再次换窗从当前颜色继续。
    using Pages = std::array<QVector4D, 2>;
    using Clock = std::chrono::steady_clock;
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
        QPointer<EffectWindow> panel;
        Rect header;
        Rect bottom;
        Pages pages;
        float turn = 0;
    };

    Pass prepare(LogicalOutput *screen, const RenderViewport &view, Region &damage);
    int pageCount() const;

    static QList<Rect> shoulders(const Rect &header, QList<Rect> sections);

private:
    // 各屏仅保留最前的最大化窗口和后两层，桌面静止时不轮询。
    QHash<LogicalOutput *, Stack> stacks;
    QTimer settle;
    void observe(EffectWindow *window);
    void refresh();
};
}
