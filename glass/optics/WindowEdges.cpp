// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowEdges.h"

#include <core/renderviewport.h>
#include <effect/effecthandler.h>
#include <wayland/surface.h>
#include <window.h>
#include <algorithm>

namespace KWin {
namespace {
/**
 * 仅在后台窗口顺序改变时读取应用图标。优先使用彩色像素，单色图标保留中性底色。
 * @param window 后一层窗口，空指针代表没有这一层
 * @return 页边颜色及可见度，无图标时使用中性色
 */
QVector4D pageColor(EffectWindow *window) {
    if (!window) return {};
    // 1. 缩小图标后按不透明度与色差加权，忽略透明留白。
    const auto image = window->icon().pixmap(16, 16).toImage().convertToFormat(QImage::Format_ARGB32);
    QVector3D sum;
    float weight = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = line[x];
            const float r = qRed(pixel), g = qGreen(pixel), b = qBlue(pixel);
            const float w = qAlpha(pixel) * (8 + std::max({r, g, b}) - std::min({r, g, b}));
            sum += QVector3D(r, g, b) * w;
            weight += w;
        }
    }
    // 2. 将代表色混入少量灰色，避免页边过亮。
    const QVector3D tint = weight ? sum / (255 * weight) : QVector3D(0.4, 0.52, 0.62);
    return QVector4D(tint * 0.72f + QVector3D(0.12, 0.14, 0.16), 1);
}

// 两条窄带同时覆盖原轮廓和新轮廓，移走窗口后及时露出真实底图。
void repaint(const WindowEdges::Layout &layout) {
    if (!layout.header.isEmpty()) effects->addRepaint(layout.header.adjusted(0, 0, 0, 4));
    if (!layout.bottom.isEmpty()) effects->addRepaint(layout.bottom.adjusted(0, -1, 0, 0));
}
}

/**
 * @param now 本帧的单调时钟时间
 * @return 从 0 到 1 的缓动进度，系统关闭动画时直接到终点
 */
float WindowEdges::Stack::progress(Clock::time_point now) const {
    if (!duration.count() || now - started >= duration) return 1;
    if (now <= started) return 0;
    const float t = std::chrono::duration<float, std::milli>(now - started).count() / duration.count();
    return t * t * (3 - 2 * t);
}

/**
 * @param f 两层共用的缓动进度
 * @return 当前两层的颜色与可见度，连续换窗时作为下一次过渡起点
 */
WindowEdges::Pages WindowEdges::Stack::colors(float f) const {
    if (f >= 1) return to;
    return {from[0] + (to[0] - from[0]) * f, from[1] + (to[1] - from[1]) * f};
}

WindowEdges::WindowEdges() {
    // 1. 在同一轮事件结束后读取已提交的窗口次序，切换动画本身不遍历窗口。
    settle.setSingleShot(true);
    connect(&settle, &QTimer::timeout, this, &WindowEdges::refresh);
    const auto schedule = [this] { if (!settle.isActive()) settle.start(); };
    connect(effects, &EffectsHandler::windowAdded, this, &WindowEdges::observe);
    connect(effects, &EffectsHandler::windowClosed, this, schedule);
    connect(effects, &EffectsHandler::windowDeleted, this, schedule);
    connect(effects, &EffectsHandler::stackingOrderChanged, this, schedule);
    connect(effects, &EffectsHandler::desktopChanged, this, schedule);
    connect(effects, &EffectsHandler::showingDesktopChanged, this, schedule);
    connect(effects, &EffectsHandler::currentActivityChanged, this, schedule);
    connect(effects, &EffectsHandler::screenLockingChanged, this, schedule);
    connect(effects, &EffectsHandler::virtualScreenGeometryChanged, this, schedule);
    connect(effects, &EffectsHandler::screenRemoved, this, [this](LogicalOutput *output) {
        stacks.remove(output);
    });

    // 2. 支持会话中途加载，已经存在的最大化窗口也加入首轮布局。
    for (auto *window : effects->stackingOrder()) observe(window);
    schedule();
}

/**
 * @param window 新建或当前已有的窗口，仅跟踪普通应用和面板
 */
void WindowEdges::observe(EffectWindow *window) {
    if (window->isDeleted() || (!window->isNormalWindow() && !window->isDock())) return;
    // 1. 普通浮窗拖动不改变叠页，最大化或顶栏位置变化才重新布局。
    const auto schedule = [this] { if (!settle.isActive()) settle.start(); };
    connect(window, &EffectWindow::windowMaximizedStateChanged, this, schedule);
    connect(window, &EffectWindow::windowFullScreenChanged, this, schedule);
    connect(window, &EffectWindow::windowDesktopsChanged, this, schedule);
    connect(window, &EffectWindow::windowHiddenChanged, this, schedule);
    connect(window, &EffectWindow::minimizedChanged, this, schedule);
    connect(window, &EffectWindow::windowFrameGeometryChanged, this, [window, schedule] {
        if (window->isDock() || (window->window() && window->window()->maximizeMode() == MaximizeFull)) schedule();
    });
    // 2. 消息岛只改变面板遮罩，窗口本身不动。遮罩变化时补画顶部取色行。
    if (window->isDock() && window->surface()) {
        connect(window->surface(), &SurfaceInterface::blurChanged, this, [this, panel = QPointer(window)] {
            if (!panel || panel->isDeleted()) return;
            const auto it = stacks.constFind(panel->screen());
            if (it != stacks.cend() && it->layout.panel == panel && !it->layout.header.isEmpty())
                effects->addRepaint(it->layout.header.adjusted(0, 0, 0, 4));
        });
    }
    schedule();
}

/**
 * 每屏只处理最前的普通最大化窗口。面板和底边都必须有足够的预留空间。
 */
void WindowEdges::refresh() {
    // 1. 从前向后取三层。同屏全屏窗口截断其后的整组，普通浮窗保留原生遮挡。
    QHash<LogicalOutput *, Layout> next;
    for (auto *screen : effects->screens()) next.insert(screen, {});
    const auto order = effects->stackingOrder();
    for (auto it = order.crbegin(); it != order.crend(); ++it) {
        auto *w = *it;
        if (w->isDeleted() || !w->screen() || !w->isVisible() || w->isHiddenByShowDesktop()
            || !w->isOnCurrentDesktop() || !w->isOnCurrentActivity()) continue;
        auto slot = next.find(w->screen());
        if (slot == next.end()) continue;
        const auto screen = w->screen()->geometry();
        const auto rect = w->frameGeometry().rounded();
        if (w->isDock() && w->windowClass().startsWith(QLatin1String("plasmashell "))
            && rect.top() == screen.top() && rect.height() >= 28 && rect.height() <= 76
            && rect.width() >= screen.width() - 24) {
            slot->panel = w;
            continue;
        }
        if (!w->isNormalWindow() || w->isMinimized() || !w->window()) continue;
        if (w->isFullScreen()) {
            if (!slot->front) next.erase(slot);
            continue;
        }
        if (w->isSkipSwitcher() || w->window()->maximizeMode() != MaximizeFull
            || rect.width() < screen.width() - 24 || !screen.contains(rect)) continue;
        if (!slot->front) {
            slot->front = w;
            slot->frame = rect;
        } else if (slot->depth < int(slot->behind.size())) {
            slot->behind[slot->depth++] = w;
        }
    }

    // 2. 在顶栏各段之间借用透明区，底边至多用八像素。绝不修改应用或面板的几何。
    for (auto it = next.begin(); it != next.end(); ++it) {
        if (!it->front) continue;
        const auto frame = it->frame;
        if (it->panel) {
            const auto panel = it->panel->frameGeometry().rounded();
            const int gap = frame.top() - panel.bottom();
            if (gap >= 0 && gap <= 10) {
                const int rise = std::clamp(panel.height() / 3, 9, 15);
                it->header = Rect(frame.x(), frame.top() - rise, frame.width(), rise);
            }
        }
        const int space = it.key()->geometry().bottom() - frame.bottom();
        if (space >= 4 && space <= 8 && it->behind[0])
            it->bottom = Rect(frame.x(), frame.bottom(), frame.width(), space);
    }

    // 3. 只为改变的输出续接页边颜色。若整组消失，立即清掉底边。
    const auto now = Clock::now();
    for (auto *screen : effects->screens()) {
        auto &stack = stacks[screen];
        const auto layout = next.value(screen);
        if (layout == stack.layout) continue;
        repaint(stack.layout);
        stack.from = stack.colors(stack.progress(now));
        stack.started = now;
        stack.duration = Effect::animationTime(std::chrono::milliseconds(150));
        for (int i = 0; i < 2; ++i) {
            if (layout.behind[i] != stack.layout.behind[i] || !layout.behind[i])
                stack.to[i] = pageColor(layout.behind[i]);
            if (!stack.from[i].w()) stack.from[i] = QVector4D(stack.to[i].toVector3D(), 0);
            if (!stack.to[i].w()) stack.to[i] = QVector4D(stack.from[i].toVector3D(), 0);
        }
        stack.layout = layout;
        repaint(layout);
    }
}

/**
 * 顶栏只多绘制窗口上沿的取色行，页边只借一行触发原窗口绘制。
 * 进入合成时使用设备坐标，几何和局部重绘请求保留逻辑坐标。
 * @param screen 本次合成的输出
 * @param view 当前屏幕视口
 * @param damage 设备像素损伤区，仅扩展与边缘相交的部分
 * @return 本帧待绘制的窄带，不可见窗口和全屏应用返回空结果
 */
WindowEdges::Pass WindowEdges::prepare(LogicalOutput *screen, const RenderViewport &view, Region &damage) {
    Pass result;
    const auto it = stacks.constFind(screen);
    if (it == stacks.cend()) return result;
    const auto &layout = it->layout;
    const auto *front = layout.front.data();
    if (!front || front->isDeleted() || front->isFullScreen() || !front->isVisible()
        || front->isHiddenByShowDesktop() || front->frameGeometry().rounded() != layout.frame) return result;
    // 1. 仅当本帧碰到相应边缘才补全窄带，避免普通应用内容刷新时增加额外绘制。
    const auto include = [&view, &damage](const Rect &rect) {
        if (damage == Region::infinite()) return true;
        const auto area = view.mapToDeviceCoordinatesAligned(rect);
        if (!damage.intersects(area)) return false;
        damage += area;
        return true;
    };
    result.front = layout.front;
    if (!layout.header.isEmpty() && layout.panel && include(layout.header.adjusted(0, 0, 0, 4))) {
        result.panel = layout.panel;
        result.header = layout.header;
    }
    // 2. 页边过渡只续约底部窄带，最后一帧完成后无需计时器。
    if (!layout.bottom.isEmpty() && include(layout.bottom.adjusted(0, -1, 0, 0))) {
        result.bottom = layout.bottom;
        const auto now = Clock::now();
        const float t = it->progress(now);
        result.pages = it->colors(t);
        result.turn = 4 * t * (1 - t);
        if (now - it->started < it->duration) effects->addRepaint(layout.bottom.adjusted(0, -1, 0, 0));
    }
    return result;
}

/** @return 当前所有输出的可见页边总层数 */
int WindowEdges::pageCount() const {
    int count = 0;
    for (const auto &stack : stacks)
        if (!stack.layout.bottom.isEmpty()) count += stack.layout.depth;
    return count;
}

/**
 * 同一对玻璃段的间隙只有足够容纳两段缓坡才延展，空间收窄时高度一并归零。
 * @param header 应用上方可用的逻辑坐标范围
 * @param sections 当前帧面板给出的各段玻璃位置，顺序不限
 * @return 两段玻璃之间足够宽的空隙，无有效空隙时为空
 */
QList<Rect> WindowEdges::shoulders(const Rect &header, QList<Rect> sections) {
    QList<Rect> result;
    if (header.isEmpty() || sections.size() < 2) return result;
    std::sort(sections.begin(), sections.end(), [](auto &a, auto &b) { return a.left() < b.left(); });
    int left = header.left() + 20;
    for (const auto &part : std::as_const(sections)) {
        const int right = std::min(part.left() - 4, header.right() - 20);
        const int width = right - left;
        if (width > 42 && left > header.left() + 20) {
            const int h = std::min(header.height(), (width - 38) / 5);
            result.append(Rect(left, header.bottom() - h, width, h));
        }
        left = std::max(left, part.right() + 4);
    }
    return result;
}
}
