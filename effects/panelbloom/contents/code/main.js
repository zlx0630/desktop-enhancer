"use strict";

/**
 * 只保存已接管的顶栏弹窗。展开完成后保留原点，关闭或切屏时释放
 */
const popups = new Map();

/**
 * 查找当前弹窗上方的同屏顶栏，只在打开时读取一次指针。
 * @param w KWin 刚加入的窗口
 * @return 顶栏下沿的逻辑坐标，普通菜单、其他面板和已带滑动效果的弹窗返回空
 */
function origin(w) {
    // 1. 原生滑动预先占用关闭角色，不能与其叠加缩放，否则画面会被裁切。
    if (!w.appletPopup || w.popupWindow || !w.screen || !w.visible || w.deleted || w.lockScreen
            || !w.windowClass.startsWith("plasmashell ") || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0 || effect.isGrabbed(w, Effect.WindowClosedGrabRole)) return null;

    // 2. 仅匹配位于顶栏下方的弹窗，允许面板浮动和主题保留的小间隙。
    const frame = w.geometry;
    if (frame.width <= 0 || frame.height <= 0) return null;
    const panel = effects.stackingOrder.find(item => {
        if (!item.dock || item.screen !== w.screen || !item.visible) return false;
        const bar = item.geometry;
        const gap = frame.y - bar.y - bar.height;
        return bar.width > bar.height && Math.abs(bar.y - w.screen.geometry.y) <= 16
            && gap >= -2 && gap <= 24 && frame.x < bar.x + bar.width && frame.x + frame.width > bar.x;
    });
    if (!panel) return null;

    // 3. 托盘弹窗可能被屏幕右边缘推偏。键盘唤起或指针不在本屏顶栏时使用弹窗中心。
    const bar = panel.geometry;
    const pos = effects.cursorPos;
    const hit = pos.y >= bar.y && pos.y < bar.y + bar.height && pos.x >= bar.x && pos.x < bar.x + bar.width
        && pos.x >= frame.x - 16 && pos.x <= frame.x + frame.width + 16;
    return {x: hit ? pos.x : frame.x + frame.width / 2, y: bar.y + bar.height};
}

/**
 * 让窗口中心随缩放靠近原点。保持实际焦点、布局、输入区域及关闭时机由 Plasma 管理。
 * @param w 被合成的弹窗
 * @param state 本次打开保留的屏幕与锚点，关闭时沿用
 * @param from 起始展开比例，快速关闭时从当前帧接续
 */
function play(w, state, from) {
    // 1. 缩放和位移使用相同的缓动曲线，使顶边贴住图标，避免从窗口中心突然放大。
    const frame = w.geometry;
    /**
     * 限制缩放幅度，日历和托盘底边的行程最多为 36 个逻辑像素
     */
    const shrink = Math.min(0.08, 36 / Math.max(1, frame.height + frame.y - state.anchor.y));
    const dx = state.anchor.x - frame.x - frame.width / 2;
    const dy = state.anchor.y - frame.y - frame.height / 2;
    const to = state.closing ? 0 : 1;
    state.duration = Math.max(1, Math.round(animationTime(state.closing ? 115 : 180) * Math.abs(to - from)));
    state.started = Date.now();

    // 2. 仅在变形时保留弹窗的背景模糊，关闭时由合成器暂存最后一帧。
    w.setData(Effect.WindowForceBlurRole, true);
    state.ids = animate({
        window: w, duration: state.duration, keepAlive: state.closing,
        curve: state.closing ? QEasingCurve.InOutCubic : QEasingCurve.OutQuint,
        animations: [
            {type: Effect.Scale, from: 1 - shrink * (1 - from), to: 1 - shrink * (1 - to)},
            {type: Effect.Translation,
                from: {value1: dx * shrink * (1 - from), value2: dy * shrink * (1 - from)},
                to: {value1: dx * shrink * (1 - to), value2: dy * shrink * (1 - to)}},
            {type: Effect.Opacity, from, to}
        ]
    });
}

/**
 * 先删除动画记录再中止合成，防止同步结束回调清除下一轮打开状态。
 * @param w 被关闭、替换或打断的弹窗
 */
function stop(w) {
    const state = popups.get(w);
    popups.delete(w);
    if (!state?.ids) return;
    w.setData(Effect.WindowForceBlurRole, null);
    cancel(state.ids);
}

/**
 * 切换托盘图标时取消同屏尚未收完的旧画面，另一屏仍独立播放。
 * @param w 新加入的弹窗
 */
function openPopup(w) {
    // 1. 只替换匹配弹窗的默认淡入，保留窗口和其他菜单的原有效果。
    const anchor = origin(w);
    if (!anchor || !effect.grab(w, Effect.WindowAddedGrabRole, true)) return;
    for (const [other, previous] of popups) {
        if (previous.closing && previous.screen === w.screen) stop(other);
    }

    // 2. 关闭时仍按这里的原点收回，不随指针在弹窗内的移动而漂移。
    const state = {anchor, screen: w.screen, closing: false};
    popups.set(w, state);
    play(w, state, 0);
}

/**
 * 接续打开动画的实际进度，避免快速点两次时闪回完整弹窗。
 * @param w 正在关闭的窗口，此时 KWin 已将其标记为删除
 */
function closePopup(w) {
    const state = popups.get(w);
    if (!state || state.closing) return;
    // 1. 从打开的五次缓动曲线还原可见比例，再结束旧动画。
    const t = state.ids ? Math.max(0, Math.min(1, (Date.now() - state.started) / state.duration)) : 1;
    stop(w);

    // 2. 锁屏、移屏或禁用动画时不保留旧快照。
    if (w.skipsCloseAnimation || !w.visible || w.screen !== state.screen || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0 || !effect.grab(w, Effect.WindowClosedGrabRole, true) || t === 0) return;
    state.closing = true;
    popups.set(w, state);
    play(w, state, 1 - (1 - t) ** 5);
}

/**
 * 会话状态改变后丢弃旧屏幕的原点和快照。
 */
function reset() {
    for (const w of popups.keys()) stop(w);
}

effects.windowAdded.connect(openPopup);
effects.windowClosed.connect(closePopup);
effects.windowDeleted.connect(w => popups.delete(w));
effects.desktopChanged.connect(reset);
effects.screenRemoved.connect(reset);
effects.screenAboutToLock.connect(reset);
effect.animationEnded.connect(w => {
    const state = popups.get(w);
    if (!state?.ids) return;
    state.ids = null;
    w.setData(Effect.WindowForceBlurRole, null);
    if (state.closing) popups.delete(w);
});
