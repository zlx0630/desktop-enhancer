"use strict";

/**
 * 每个窗口同时只保留一组过渡。记录 KWin 动画编号、待结束的属性数和预计结束时间（毫秒）。
 * 手动拖动仅有亮度反馈，快捷键换屏可在本组动画上继续调整目标。
 */
const running = new Map();

/**
 * 最近一次屏幕布局变化的时间（毫秒）。插拔后 KWin 会自动重排窗口，初始化时不限制换屏。
 */
let layoutChangedAt = -Infinity;

/**
 * 停止当前窗口的过渡，交还给拖动、最小化、全屏或关闭动画。
 * @param win 被打断的窗口
 */
function stop(win) {
    const state = running.get(win);
    if (!state) return;
    running.delete(win);
    cancel(state.ids);
}

/**
 * 屏幕布局、桌面或会话状态改变后，旧的合成坐标不再可靠。
 */
function reset() {
    for (const win of running.keys()) stop(win);
}

/**
 * 插拔或重排显示器时丢弃原路径，屏幕移除后不再读它的几何属性。
 * @param removed 已断开的屏幕，添加屏幕和单纯重排时为空
 */
function layoutChanged(removed) {
    reset();
    layoutChangedAt = Date.now();
    if (!removed) return;
    for (const win of effects.stackingOrder) {
        if (win.passOutput === removed) win.passOutput = null;
    }
}

/**
 * 判断窗口中心是否在指定屏幕内，过滤显示器重新布局造成的输出变化。
 * @param screen KWin 逻辑屏幕
 * @param frame 对应时刻的窗口外框
 * @return 窗口中心位于屏幕范围内时为真
 */
function containsCenter(screen, frame) {
    const area = screen.geometry;
    const x = frame.x + frame.width / 2;
    const y = frame.y + frame.height / 2;
    return area && x >= area.x && x < area.x + area.width
        && y >= area.y && y < area.y + area.height;
}

/**
 * KWin 将 Position 的负数视为禁用该轴。以虚拟桌面左上角为原点，绘制时补回偏移。
 * @param frame 窗口外框
 * @param origin 虚拟桌面的全局坐标
 * @return KWin 动画使用的非负中心坐标
 */
function center(frame, origin) {
    return {value1: frame.x + frame.width / 2 - origin.x, value2: frame.y + frame.height / 2 - origin.y};
}

/**
 * 取窗口两条边沿同一方向移动的共同距离，剔除单边缩放造成的中心偏移。
 * @param shift 左边或上边的位移（逻辑像素）
 * @param growth 宽度或高度的变化量（逻辑像素）
 * @return 两边同向移动的逻辑像素数，反向或固定任一边时为零
 */
function travel(shift, growth) {
    const opposite = shift + growth;
    return shift * opposite > 0 ? Math.min(Math.abs(shift), Math.abs(opposite)) : 0;
}

/**
 * 快捷键换屏时让外框和中心同步移动。连续换屏及 Wayland 补交尺寸时从渲染中的位置续接。
 * @param win 已由 KWin 移动的窗口
 * @param old 变动前的窗口外框
 * @param frame 目标窗口外框
 * @param duration 剩余动画时长，单位为毫秒
 */
function slide(win, old, frame, duration) {
    // 1. 中心和尺寸同步移动。只有虚拟桌面原点偏离零时才需要额外平移。
    const origin = effects.virtualScreenGeometry;
    const animations = [
        {type: Effect.Position, from: center(old, origin), to: center(frame, origin)},
        {type: Effect.Size, from: {value1: old.width, value2: old.height},
            to: {value1: frame.width, value2: frame.height}}
    ];
    if (origin.x || origin.y) {
        const offset = {value1: origin.x, value2: origin.y};
        animations.push({type: Effect.Translation, from: offset, to: offset});
    }

    // 2. 合成器从当前插值改向，不依赖按键时间估算画面。任一属性已结束就撤掉整组偏移。
    const state = running.get(win);
    if (state && !state.drag) {
        for (let i = 0; i < animations.length; ++i) {
            if (!retarget(state.ids[i], animations[i].to, duration)) return stop(win);
        }
        state.until = Date.now() + duration;
        return;
    }

    // 3. 将提亮放在最后，只在首次换屏时播放。正弦曲线在行程中点达到峰值，起止亮度均为原值。
    stop(win);
    animations.push({type: Effect.Brightness, curve: QEasingCurve.SineCurve, from: 1, to: 1.065});
    const ids = animate({window: win, duration, curve: QEasingCurve.InOutSine, keepAlive: false, animations});
    running.set(win, {ids, remaining: ids.length, drag: false, until: Date.now() + duration});
}

/**
 * 只在窗口中心换屏时触发接力，位置、焦点和桌面归属始终由 KWin 管理。
 * @param win 外框发生变化的窗口
 * @param old 变化前的窗口外框
 */
function moved(win, old) {
    const previous = win.passOutput;
    const output = win.screen;
    const state = running.get(win);

    // 1. 同屏拖动不参与计算。跳过动画时也更新屏幕记录，避免下次从过期位置起步。
    if (previous === output && (!state || state.drag)) return;
    win.passOutput = output;
    if (!previous || !output || win !== effects.activeWindow || !win.visible || win.minimized
            || win.fullScreen || win.deleted || win.resize || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0) return stop(win);
    const frame = win.geometry;
    if (Math.min(old.width, old.height, frame.width, frame.height) < 64
            || !containsCenter(previous, old) || !containsCenter(output, frame)) return stop(win);

    // 2. 手动拖动保持跟手。边界附近反复换屏时，距上次越界不足 300 毫秒就略过反馈。
    if (win.move) {
        if (old.width !== frame.width || old.height !== frame.height) return;
        const now = Date.now();
        const elapsed = now - win.passLastCrossing;
        win.passLastCrossing = now;
        if (state || (elapsed >= 0 && elapsed < 300)) return;
        const ids = animate({
            window: win, type: Effect.Brightness, duration: animationTime(170),
            curve: QEasingCurve.SineCurve, from: 1, to: 1.05, keepAlive: false
        });
        running.set(win, {ids, remaining: ids.length, drag: true});
        return;
    }

    // 3. 跨屏后若客户端补交了外框，只修正剩余路径，不重新计时。
    if (previous === output) {
        const remaining = state.until - Date.now();
        if (remaining > 0) slide(win, old, frame, remaining);
        else stop(win);
        return;
    }

    // 4. 略过布局变动后 250 毫秒内的自动重排和窗口单边放大造成的换屏。
    const sinceLayout = Date.now() - layoutChangedAt;
    if (sinceLayout >= 0 && sinceLayout < 250) return stop(win);
    const dx = travel(frame.x - old.x, frame.width - old.width);
    const dy = travel(frame.y - old.y, frame.height - old.height);
    const distance = Math.hypot(dx, dy);
    const area = output.geometry;
    if (distance < Math.min(area.width, area.height) * 0.3) return stop(win);

    // 5. 每移动 30 个逻辑像素增加 1 毫秒。连按时缩短行程，保留首次提亮所需的剩余时间。
    const duration = state && !state.drag ? Math.max(state.until - Date.now(), animationTime(165))
        : animationTime(Math.min(245, 175 + Math.round(distance / 30)));
    slide(win, old, frame, duration);
}

/**
 * 对新建和已有普通窗口记录所在屏幕，不在初次显示时播放接力。
 * @param win KWin 管理的窗口
 */
function watch(win) {
    if (!win.normalWindow || !win.managed || win.popupWindow || win.lockScreen) return;
    win.passOutput = win.screen;
    win.passLastCrossing = -Infinity;
    win.windowFrameGeometryChanged.connect(moved);
    win.windowStartUserMovedResized.connect(stop);
    win.windowFullScreenChanged.connect(stop);
    win.windowHiddenChanged.connect(stop);
    win.minimizedChanged.connect(stop);
}

// KWin 6.8 每个属性结束都会发一次信号，脚本收到的编号恒为零。亮度先结束时仍需保留改向能力。
effect.animationEnded.connect(win => {
    const state = running.get(win);
    if (!state) return;
    state.remaining -= 1;
    if (state.remaining === 0) running.delete(win);
});
effect.configChanged.connect(reset);
effects.screenAdded.connect(() => layoutChanged());
effects.screenRemoved.connect(layoutChanged);
effects.virtualScreenGeometryChanged.connect(layoutChanged);
effects.screenAboutToLock.connect(reset);
effects.desktopChanged.connect(reset);
effects.hasActiveFullScreenEffectChanged.connect(reset);
effects.windowClosed.connect(stop);
effects.windowAdded.connect(watch);
effects.stackingOrder.forEach(watch);
