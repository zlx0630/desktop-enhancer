"use strict";

/**
 * 记录最近一次神灯过渡的起始时间，单位为毫秒。普通聚焦不参与连续点击计时。
 */
let lastTransition = 0;
/**
 * 任务管理器从鼠标释放到通知窗口激活的最长等待时间，单位为毫秒。
 */
const activationMs = 220;
/**
 * 每个在途窗口独占着色器参数，动画结束后复用实例，避免双屏或成组最小化时串位。
 */
const shaders = [effect.addFragmentShader(Effect.MapTexture, "lamp.frag")];
/**
 * 仅保存本次点击命中的候选窗口，切换焦点、桌面或再次按键时丢弃。
 */
let click = null;
/**
 * 顶栏右半区系统托盘点击的一次性锚点，用于置前或从托盘还原窗口时统一神灯路径。
 */
let trayClick = null;
/**
 * 按窗口保存动画编号、方向和起始时间，完成或被打断后释放。
 */
const running = new Map();

/**
 * 用全局逻辑坐标判断点击是否落在面板或图标内。
 * @param rect 面板或任务图标的矩形
 * @param pos 当前指针位置
 * @return 是否命中，空矩形不命中
 */
function contains(rect, pos) {
    return pos.x >= rect.x && pos.x < rect.x + rect.width
        && pos.y >= rect.y && pos.y < rect.y + rect.height;
}

/**
 * 判断窗口是否可以参与当前桌面的置前动画。
 * @param w KWin 窗口
 * @return 普通可见窗口且没有进入最小化、全屏或交互调整状态
 */
function eligible(w) {
    return w && w.normalWindow && w.managed && !w.deleted && w.visible && w.onCurrentDesktop
        && !w.minimized && !w.fullScreen && !w.move && !w.resize && !w.skipSwitcher
        && !w.lockScreen && !w.popupWindow && !!w.screen;
}

/**
 * 在窗口被提到前台之前确认同屏遮挡关系。
 * @param stack 从底到顶排列的窗口
 * @param index 目标窗口所在位置
 * @return 同一屏幕上方是否存在重叠的普通窗口
 */
function covered(stack, index) {
    const w = stack[index];
    const a = w.geometry;
    for (let j = index + 1; j < stack.length; ++j) {
        const other = stack[j];
        if (other.screen !== w.screen || !eligible(other)) continue;
        const b = other.geometry;
        if (a.x < b.x + b.width && a.x + a.width > b.x
                && a.y < b.y + b.height && a.y + a.height > b.y) return true;
    }
    return false;
}

/**
 * 只在顶栏左键点击时匹配任务图标，不拦截事件、不修改窗口状态。
 * @param pos 全局指针坐标
 * @param oldPos 前次指针坐标
 * @param buttons 当前鼠标键集合
 * @param previous 前次鼠标键集合
 * @param modifiers 当前修饰键
 */
function panelClick(pos, oldPos, buttons, previous, modifiers) {
    // 1. 高频移动直接返回，拖出图标、组合键和右键不视作普通点击。
    if (buttons === previous && (!click || !modifiers)) return;
    if (click && previous === 1 && buttons === 0 && !modifiers) {
        click.targets = click.targets.filter(w => w && !w.deleted && contains(w.iconGeometry, pos));
        if (click.targets.length) click.until = Date.now() + activationMs;
        else click = null;
        return;
    }
    if (trayClick && previous === 1 && buttons === 0 && !modifiers) {
        if (Math.abs(pos.x - trayClick.x) <= 24) trayClick.until = Date.now() + 380;
        else trayClick = null;
        return;
    }
    click = null;
    trayClick = null;
    if (previous || buttons !== 1 || modifiers || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0) return;

    // 2. 先定位被点中的顶栏，再记录本屏被挡住的窗口，已最小化窗口单独监听状态变化。
    const stack = effects.stackingOrder;
    const panel = stack.find(w => w.dock && w.visible && w.screen && contains(w.geometry, pos)
        && w.geometry.width > w.geometry.height
        && w.geometry.y < w.screen.geometry.y + w.screen.geometry.height / 2);
    if (!panel) return;
    const targets = stack.filter((w, i) => w !== effects.activeWindow && eligible(w)
        && w.screen === panel.screen && contains(w.iconGeometry, pos) && covered(stack, i));
    if (targets.length) {
        click = { targets, until: 0 };
        return;
    }
    const bar = panel.geometry;
    if (pos.x > bar.x + bar.width * 0.55 && pos.x < bar.x + bar.width - 40) {
        trayClick = {
            x: pos.x,
            edge: bar.y + bar.height,
            screen: panel.screen,
            targets: stack.filter((w, i) => w !== effects.activeWindow && eligible(w)
                && w.screen === panel.screen && covered(stack, i)),
            until: 0
        };
    }
}

/**
 * 结束指定窗口的动画，其他窗口可继续收起或还原。
 * @param w KWin 窗口
 * @param interrupt 主动中断时才取消合成器动画，正常结束时由 KWin 收尾
 */
function finish(w, interrupt) {
    const state = running.get(w);
    if (!state) return;
    running.delete(w);
    w.windowFrameGeometryChanged.disconnect(stop);
    if (interrupt) cancel(state.ids);
    shaders.push(state.shader);
}

/**
 * 窗口实际位置或大小改变后，旧绘制区域失效。
 * @param w 几何发生变化的窗口
 */
function stop(w) {
    finish(w, true);
}

/**
 * 按窗口所在屏幕寻找顶栏及图标，兼容未向 KWin 发布图标位置的任务。
 * @param w 需要收起或展开的窗口
 * @return 同屏图标横坐标、宽度与面板下沿，缺少图标时使用同屏顶栏中心
 */
function anchor(w) {
    // 1. 只接受目标屏幕内的图标，避免跨屏移动后沿用上一屏的旧位置。
    const screen = w.screen.geometry;
    const rect = w.iconGeometry;
    const center = {x: rect.x + rect.width / 2, y: rect.y + rect.height / 2};
    const valid = rect.width > 0 && rect.height > 0 && contains(screen, center);
    const panels = effects.stackingOrder.filter(p => p.dock && p.screen === w.screen
        && p.geometry.width > p.geometry.height && p.geometry.y < screen.y + screen.height / 2);
    const panel = (valid && panels.find(p => contains(p.geometry, center))) || panels[0];

    // 2. 隐藏面板按屏幕上沿定位，保留没有面板时已有的同屏图标位置。
    const bar = panel ? panel.geometry : screen;
    const edge = panel ? Math.max(screen.y, bar.y + bar.height) : screen.y;
    if (valid) return {x: rect.x, width: rect.width, edge};
    return {x: bar.x + bar.width / 2 - 16, width: 32, edge};
}

/**
 * 根据图标与窗口的距离确定动画时长，连续点选时限制最长时长。
 * @param frame 目标窗口边框
 * @param icon 同屏任务图标
 * @param edge 面板下沿的纵坐标
 * @return 应用系统速度倍率后的毫秒数
 */
function transitionDuration(frame, icon, edge) {
    // 1. 沿用 400 毫秒的连续点击判定。
    const now = Date.now();
    const repeated = lastTransition > 0 && now >= lastTransition && now - lastTransition < 400;
    lastTransition = now;

    // 2. 连点时缩短起步时间并减半距离增量，节拍与 appflow 保持一致。
    const dx = frame.x + frame.width / 2 - (icon.x + icon.width / 2);
    const distance = Math.hypot(dx, frame.y + frame.height - edge);
    if (repeated) return animationTime(Math.min(150, 125 + Math.round(distance * 0.018)));
    return animationTime(Math.min(210, 170 + Math.round(distance * 0.032)));
}

/**
 * 从同一条曲线的任意位置开始收起或展开。合成时只修改绘制结果，不修改窗口状态。
 * @param w KWin 窗口
 * @param to 目标展开比例，0 表示收起，1 表示完全展开
 * @param raise 是否由顶栏置前触发，只有置前动画需要在失焦时中断
 */
function transition(w, to, raise, customAnchor = null) {
    // 1. 合成器只推进时间，反向时沿用上次的进度，由着色器还原对应的变形。
    const previous = running.get(w);
    let from = 1 - to;
    if (previous) {
        const elapsed = Math.max(0, Date.now() - previous.start);
        const time = Math.min(1, elapsed / previous.duration);
        from = previous.from + (previous.to - previous.from) * time;
        stop(w);
    }
    if (from === to || effects.hasActiveFullScreenEffect || effects.animationTimeFactor === 0) return;

    // 2. 用窗口和图标的并集包住弯曲路径，图标位于窗口左右两侧时也能完整绘制。
    const icon = customAnchor || anchor(w);
    const edge = icon.edge;
    const frame = w.geometry;
    const box = w.expandedGeometry;
    const distance = frame.y + frame.height - edge;
    const body = Math.min(frame.height, distance);
    if (frame.width <= 0 || body <= 0 || box.width <= 0 || box.height <= 0) return;
    const left = Math.min(box.x, icon.x);
    const top = Math.min(box.y, edge);
    const width = Math.max(box.x + box.width, icon.x + icon.width) - left;
    const height = box.y + box.height - top;
    const scale = { value1: width / box.width, value2: height / box.height };

    // 3. KWin 以窗口框中心缩放，按实际阴影留白补偿绘制区域的位置。
    const offset = {
        value1: left - box.x + (scale.value1 - 1) * (frame.x + frame.width / 2 - box.x),
        value2: top - box.y + (scale.value2 - 1) * (frame.y + frame.height / 2 - box.y)
    };
    const lamp = shaders.pop() || effect.addFragmentShader(Effect.MapTexture, "lamp.frag");
    effect.setUniform(lamp, "targetRect", [(box.x - left) / width, (box.y - top) / height,
        box.width / width, box.height / height]);
    effect.setUniform(lamp, "sourceEdge", [(icon.x - left) / width, (edge - top) / height,
        icon.width / width, body / height]);

    // 4. 底边位移按进度的四次方增长，用无阴影的窗口高度计算它刚好到达图标的时刻。
    const span = distance / body;
    effect.setUniform(lamp, "travel", [span, Math.sqrt(Math.sqrt(span / (span + 1)))]);

    // 5. 保持收起和展开路径互逆，按剩余行程缩短快速反向时的时长。
    const duration = Math.max(1, Math.round(transitionDuration(frame, icon, edge) * Math.abs(to - from)));
    const ids = animate({
        window: w, duration,
        curve: QEasingCurve.Linear, keepAlive: false,
        animations: [
            {type: Effect.Scale, from: scale, to: scale},
            {type: Effect.Translation, from: offset, to: offset},
            {type: Effect.ShaderUniform, fragmentShader: lamp, uniform: "openness", from, to}
        ]
    });
    running.set(w, {ids, shader: lamp, from, to, start: Date.now(), duration, raise});
    w.windowFrameGeometryChanged.connect(stop);
}

/**
 * 消费一次点击，仅对刚刚命中图标的同一窗口播放动画。
 * @param w 新激活的窗口，失焦时可能为空
 */
function activate(w) {
    // 1. 最小化会把焦点交给另一个窗口，还原也会产生激活事件，均不能打断状态动画。
    for (const [window, state] of running) {
        if (state.raise && window !== w) stop(window);
    }
    if (!w) return;
    if (click) {
        const pending = click;
        click = null;
        if (pending.until >= Date.now() && pending.targets.includes(w) && eligible(w)) {
            transition(w, 1, true);
            return;
        }
    }
    if (trayClick) {
        const tc = trayClick;
        trayClick = null;
        if (tc.until >= Date.now() && tc.screen === w.screen && tc.targets.includes(w) && eligible(w)) {
            transition(w, 1, true, {x: tc.x - 16, width: 32, edge: tc.edge});
        }
    }
}

/**
 * 顶栏按钮、标题栏最小化和系统快捷键统一由窗口状态驱动。
 * @param w 状态发生变化的窗口，最小化时 visible 已为 false
 */
function minimizedChanged(w) {
    click = null;
    if (!w || w.deleted || !w.screen || !w.onCurrentDesktop || w.lockScreen || w.popupWindow) return;
    if (!w.minimized && trayClick && trayClick.until >= Date.now() && trayClick.screen === w.screen) {
        const tc = trayClick;
        trayClick = null;
        transition(w, 1, false, {x: tc.x - 16, width: 32, edge: tc.edge});
        return;
    }
    transition(w, w.minimized ? 0 : 1, false);
}

/**
 * 为已存在和新增的普通窗口及对话框订阅最小化状态，首次创建不播放神灯。
 * @param w 被纳入 KWin 管理的窗口
 */
function watch(w) {
    if (w.managed && (w.normalWindow || w.dialog) && !w.dock && !w.lockScreen && !w.popupWindow)
        w.minimizedChanged.connect(minimizedChanged);
}

/**
 * 切换桌面、切屏、锁屏或进入窗口选择器时清空点击和在途动画。
 */
function reset() {
    lastTransition = 0;
    click = null;
    trayClick = null;
    for (const w of running.keys()) stop(w);
}

effects.mouseChanged.connect(panelClick);
effects.windowActivated.connect(activate);
effects.tabBoxAdded.connect(reset);
effects.desktopChanged.connect(reset);
effects.screenRemoved.connect(reset);
effects.screenAboutToLock.connect(reset);
effects.windowClosed.connect(w => {
    if (click && click.targets.includes(w)) click = null;
    if (trayClick) trayClick.targets = trayClick.targets.filter(item => item !== w);
    stop(w);
});
effect.animationEnded.connect(w => finish(w, false));
effects.windowAdded.connect(watch);
effects.stackingOrder.forEach(watch);
