// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowEdges.h"

#include <core/renderviewport.h>
#include <effect/effecthandler.h>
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

// 重绘新旧页边范围，移走窗口后及时露出真实底图。
void repaint(const WindowEdges::Layout &layout) {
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

/**
 * @param now 当前帧时间，连续操作时也用它确定下一次移动的起点
 * @return 与面板短线相同的三次减速曲线上的横坐标
 */
qreal WindowEdges::TrayLink::position(Clock::time_point now) const {
    if (!duration.count() || now >= started + duration) return to;
    const auto rest = 1.0 - std::chrono::duration<double, std::milli>(now - started).count() / duration.count();
    return to + (from - to) * rest * rest * rest;
}

/**
 * @param center 活动图标中心
 * @param popup 当前弹窗玻璃的实际外框，含展开动画的位移
 * @param sections 同一屏的玻璃段
 * @return 仅覆盖上下玻璃之间的接缝，两端圆角空间不足时缩短或跳过
 */
Rect WindowEdges::TrayLink::band(int center, const Rect &popup, const QList<Rect> &sections) {
    for (const auto &section : sections) {
        // 1. 只允许在同一横坐标相接，避免将侧栏、已移开的浮窗或下层应用串到面板上。
        if (center < section.left() || center >= section.right()) continue;
        const int gap = popup.top() - section.bottom();
        if (gap < 1 || gap > 28) return {};
        // 2. 首尾图标中心紧贴圆角切点。允许连接处向内收最多半个标记，避免首项完全断开。
        const int margin = qRound(section.height() / 3.0);
        const int left = std::max(section.left() + margin, popup.left() + 10);
        const int right = std::min(section.right() - margin, popup.right() - 10);
        if (right - left < 32) return {};
        const int x = std::clamp(center, left + 16, right - 16);
        if (std::abs(center - x) > 9) return {};
        const int half = std::min({28, x - left, right - x});
        return Rect(x - half, section.bottom(), 2 * half, gap);
    }
    return {};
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
 * @param window 新建或当前已有的窗口，仅跟踪普通应用
 */
void WindowEdges::observe(EffectWindow *window) {
    if (window->isDeleted() || !window->isNormalWindow()) return;
    // 1. 普通浮窗拖动不改变叠页，最大化窗口的位置变化才重新布局。
    const auto schedule = [this] { if (!settle.isActive()) settle.start(); };
    connect(window, &EffectWindow::windowMaximizedStateChanged, this, schedule);
    connect(window, &EffectWindow::windowFullScreenChanged, this, schedule);
    connect(window, &EffectWindow::windowDesktopsChanged, this, schedule);
    connect(window, &EffectWindow::windowHiddenChanged, this, schedule);
    connect(window, &EffectWindow::minimizedChanged, this, schedule);
    connect(window, &EffectWindow::windowFrameGeometryChanged, this, [window, schedule] {
        if (window->window() && window->window()->maximizeMode() == MaximizeFull) schedule();
    });
    // 2. 新窗口进入堆叠后更新本屏页边。
    schedule();
}

/**
 * 每屏只处理最前的普通最大化窗口。只在底边留白足够时绘制。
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

    // 2. 只使用底边已有的留白，窗口和顶栏的几何保持不变。
    for (auto it = next.begin(); it != next.end(); ++it) {
        if (!it->front) continue;
        const auto frame = it->frame;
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
 * 页边只借一行触发原窗口绘制。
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
    // 1. 仅在前台窗口下方有页边时处理损伤。
    if (layout.bottom.isEmpty()) return result;
    result.front = layout.front;
    // 2. 单独刷新应用最后一行不影响页边。底边受损时只补画相交区间和正上方的一行。
    const Rect area = view.mapToDeviceCoordinatesAligned(layout.bottom);
    if (damage == Region::infinite() || damage.contains(area)) {
        result.bottomClip = layout.bottom;
    } else if (damage.intersects(area)) {
        result.bottomClip = pageClip(layout.bottom, view.mapFromDeviceCoordinatesAligned((damage & area).boundingRect()));
    }
    if (result.bottomClip.isEmpty()) return result;
    if (damage != Region::infinite())
        damage += view.mapToDeviceCoordinatesAligned(result.bottomClip.adjusted(0, -1, 0, 0));
    result.bottom = layout.bottom;
    // 3. 换窗时两层都在移动，继续请求完整底边，落定后停止。
    const auto now = Clock::now();
    const float t = it->progress(now);
    result.pages = it->colors(t);
    result.turn = 4 * t * (1 - t);
    if (now - it->started < it->duration) effects->addRepaint(layout.bottom.adjusted(0, -1, 0, 0));
    return result;
}

/**
 * @param bottom 完整页边的逻辑坐标
 * @param dirty 本帧与页边相交的损伤范围
 * @return 被触及的横向区间，保留两页完整高度，未相交时返回空
 */
Rect WindowEdges::pageClip(const Rect &bottom, const Rect &dirty) {
    const auto hit = bottom & dirty;
    return hit.isEmpty() ? Rect() : Rect(hit.left(), bottom.top(), hit.width(), bottom.height());
}

/** @return 当前所有输出的可见页边总层数 */
int WindowEdges::pageCount() const {
    int count = 0;
    for (const auto &stack : stacks)
        if (!stack.layout.bottom.isEmpty()) count += stack.layout.depth;
    return count;
}
}
