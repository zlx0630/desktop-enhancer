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
    if (!layout.bottom.isEmpty()) effects->addRepaint(layout.bottom);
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
 * 每屏只处理最前的普通最大化窗口。顶栏和底部分别按本屏实际留白决定是否绘制。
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
        if (it->panel) it->header = headerBand(frame, it->panel->frameGeometry().rounded());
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
 * 上沿跟随前台窗口取色，底部页边独立提交。两处分别检查损伤。
 * 进入合成时使用设备坐标，几何和局部重绘请求保留逻辑坐标。
 * @param screen 本次合成的输出
 * @param view 当前屏幕视口
 * @param damage 设备像素损伤区，仅扩展与边缘相交的部分
 * @param sliding 横滑时由合成器提供两侧桌面的可见范围
 * @return 本帧待绘制的窄带，不可见窗口和全屏应用返回空结果
 */
WindowEdges::Pass WindowEdges::prepare(LogicalOutput *screen, const RenderViewport &view, Region &damage, bool sliding) {
    // 置前事件可能比零延迟定时器早一帧。仅在有待处理的布局变动时取一次最新堆叠。
    if (settle.isActive()) {
        settle.stop();
        refresh();
    }
    Pass result;
    const auto it = stacks.constFind(screen);
    if (it == stacks.cend()) return result;
    const auto &layout = it->layout;
    // 滑屏时新桌面可能没有窗口，不能用新桌面的前台窗口决定旧桌面是否还可见。
    if (sliding) {
        result.sliding = true;
        result.panel = layout.panel;
        return result;
    }
    const auto *front = layout.front.data();
    if (!front || front->isDeleted() || front->isFullScreen() || !front->isVisible()
        || front->isHiddenByShowDesktop() || front->frameGeometry().rounded() != layout.frame) return result;
    if (!front->window() || front->opacity() < 0.995) return result;
    result.front = layout.front;
    // 1. 顶部和取色行一起刷新。即使只有一个最大化窗口，也保留顶栏弧线。
    if (!layout.header.isEmpty() && layout.panel) {
        const Rect band = view.mapToDeviceCoordinatesAligned(layout.header.adjusted(0, 0, 0, 4));
        if (damage == Region::infinite() || damage.intersects(band)) {
            if (damage != Region::infinite()) damage += band;
            result.panel = layout.panel;
            result.header = layout.header;
        }
    }
    if (layout.bottom.isEmpty()) return result;
    // 2. 单独刷新应用最后一行不影响页边。底边受损时只补齐相交区间内的两层。
    const Rect area = view.mapToDeviceCoordinatesAligned(layout.bottom);
    if (damage == Region::infinite() || damage.contains(area)) {
        result.bottomClip = layout.bottom;
    } else if (damage.intersects(area)) {
        result.bottomClip = pageClip(layout.bottom, view.mapFromDeviceCoordinatesAligned((damage & area).boundingRect()));
    }
    if (result.bottomClip.isEmpty()) return result;
    if (damage != Region::infinite())
        damage += view.mapToDeviceCoordinatesAligned(result.bottomClip);
    result.bottom = layout.bottom;
    // 3. 换窗时两层都在移动，继续请求完整底边，落定后停止。
    const auto now = Clock::now();
    const float t = it->progress(now);
    result.pages = it->colors(t);
    result.turn = 4 * t * (1 - t);
    if (now - it->started < it->duration) effects->addRepaint(layout.bottom);
    return result;
}

/**
 * 常规换窗与虚拟桌面滑动沿用相同的顶栏留白。
 * @param frame 最大化窗口未平移前的逻辑矩形
 * @param panel 同一输出的顶栏位置
 * @return 只在宽度接近全屏且紧邻顶栏时返回可延展的窄带
 */
Rect WindowEdges::headerBand(const Rect &frame, const Rect &panel) {
    // 窗口脱离顶栏、跨屏或分屏时不借用上方空间。
    const int gap = frame.top() - panel.bottom();
    if (panel.isEmpty() || frame.isEmpty() || gap < 0 || gap > 10
        || frame.width() < panel.width() - 24 || frame.left() < panel.left() - 24
        || frame.right() > panel.right() + 24) return {};
    const int rise = std::clamp(panel.height() / 3, 9, 15);
    return Rect(frame.x(), frame.top() - rise, frame.width(), rise);
}

/**
 * 收集滑动时两侧桌面的可见窗口上沿，空白区域不参与绘制。
 * @param band 窗口平移前在本屏顶栏下可用的区域
 * @param offset 横向位移，单位为逻辑像素
 * @param clip 本次窗口绘制在全局逻辑坐标下的裁切区
 */
void WindowEdges::Pass::includeSlide(const Rect &band, int offset, const Region &clip) {
    // 1. 先按位移裁掉屏幕外部分，再排除另一块屏幕的绘制回调。
    const auto visible = clip & (band.translated(offset, 0) & band);
    if (visible.isEmpty()) return;
    // 2. 保留完整的取色坐标，几何只覆盖实际露出的区段。
    header = band;
    slideClip += visible;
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
