"use strict";

/**
 * 每个窗口只保留一次打开或关闭过渡。等待图标期间也能被最小化、切屏或关闭打断。
 */
const transitions = new Map();

/**
 * 判断这次过渡是否仍归本特效处理，排除锁屏、菜单、全屏和桌面外壳。
 * @param w KWin 窗口，关闭时窗口已标记删除但仍可绘制
 * @param role 新建或关闭的动画所有权
 * @return 是否可以播放
 */
function eligible(w, role) {
    if (!w || !w.screen || !w.visible || !w.onCurrentDesktop || !w.managed
            || !(w.normalWindow || w.dialog) || w.dock || w.popupWindow || w.appletPopup
            || w.outline || w.lockScreen || w.splash || w.fullScreen || w.minimized
            || effects.hasActiveFullScreenEffect || effects.animationTimeFactor === 0
            || effect.isGrabbed(w, role)) return false;
    if (role === Effect.WindowAddedGrabRole ? w.deleted : w.skipsCloseAnimation) return false;
    if (w.tag === "region-editor" || /^(ksmserver|ksmserver-logout-greeter|ksplashqml) /.test(w.windowClass)) return false;
    return w.hasDecoration || !w.windowClass.startsWith("plasmashell ");
}

/**
 * 按屏幕逻辑坐标计算图标中心到窗口中心的偏移，保持窗口比例，忽略另一屏的旧位置。
 * @param w 正在打开的普通窗口
 * @return 初始比例和位移，缺少有效锚点时返回空
 */
function origin(w) {
    const icon = w.iconGeometry;
    const screen = w.screen.geometry;
    const frame = w.geometry;
    if (icon.width <= 0 || icon.height <= 0 || frame.width <= 0 || frame.height <= 0) return null;
    const x = icon.x + icon.width / 2;
    const y = icon.y + icon.height / 2;
    if (x < screen.x || x >= screen.x + screen.width || y < screen.y || y >= screen.y + screen.height) return null;
    return {
        scale: Math.min(0.25, Math.max(0.025, Math.min(icon.width / frame.width, icon.height / frame.height))),
        offset: {value1: x - frame.x - frame.width / 2, value2: y - frame.y - frame.height / 2}
    };
}

/**
 * 清除本次订阅和临时模糊标记，正常结束时让 KWin 自己释放动画。
 * @param w 过渡所属窗口
 * @param interrupt 主动打断时取消仍在合成的动画
 */
function finish(w, interrupt) {
    const state = transitions.get(w);
    if (!state) return;
    transitions.delete(w);
    if (state.role === Effect.WindowAddedGrabRole) {
        w.minimizedChanged.disconnect(stop);
        w.windowStartUserMovedResized.disconnect(stop);
    }
    if (!state.pending) {
        w.setData(Effect.WindowForceBackgroundContrastRole, null);
        w.setData(Effect.WindowForceBlurRole, null);
    }
    if (interrupt) cancel(state.ids);
}

/**
 * 交互接管窗口时立即停止变形，防止与神灯或拖动效果叠加。
 * @param w 被操作的窗口
 */
function stop(w) {
    finish(w, true);
}

/**
 * 同步缩放、位移和淡入淡出，窗口实际位置与输入区域保持不变。
 * @param w 当前窗口
 * @param state 本次过渡，所有分量同时结束
 * @param anchor 本屏任务图标的相对位置，无图标或关闭时为空
 */
function play(w, state, anchor) {
    // 1. 从图标展开时先加速显现。对话框和无图标的任务在原位轻微放大。
    const opening = state.role === Effect.WindowAddedGrabRole;
    const animations = [
        {type: Effect.Scale, from: opening ? (anchor?.scale ?? 0.95) : 1, to: opening ? 1 : 0.945},
        {type: Effect.Opacity, from: opening ? 0 : 1, to: opening ? 1 : 0,
            curve: opening ? QEasingCurve.OutQuart : QEasingCurve.InOutQuad}
    ];
    if (anchor) animations.push({type: Effect.Translation, from: anchor.offset, to: {value1: 0, value2: 0}});

    // 2. 仅关闭时保留窗口快照。所有分量使用同一时长，首个结束信号即可清理。
    state.pending = false;
    w.setData(Effect.WindowForceBackgroundContrastRole, true);
    w.setData(Effect.WindowForceBlurRole, true);
    state.ids = animate({
        window: w, animations, keepAlive: !opening,
        duration: animationTime(anchor ? 175 : (opening ? 135 : 125)),
        curve: opening ? QEasingCurve.OutQuint : QEasingCurve.InOutQuad
    });
}

/**
 * 首帧不露出最终尺寸，利用合成帧之间的间隔接收顶栏发布的坐标。
 * @param w 新窗口
 * @param state 本窗口的等待起点和动画编号
 */
function openFrame(w, state) {
    const anchor = origin(w);
    // 1. 顶栏异步布局，等待约 36 毫秒以内的坐标。超时或系统时钟回拨就原位展开。
    const elapsed = Date.now() - state.started;
    if (!anchor && elapsed >= 0 && elapsed < 36) {
        state.ids = animate({window: w, type: Effect.Opacity, from: 0, to: 0, duration: 1, keepAlive: false});
        return;
    }
    // 2. 使用启动这一帧的实际窗口大小，允许初始布局修正窗口边距。
    play(w, state, anchor);
}

/**
 * 只接管新建或销毁，普通激活、最小化和还原继续由原特效处理。
 * @param w 状态变化的窗口
 * @param role 新建或关闭的动画所有权
 */
function start(w, role) {
    // 1. 短命窗口尚未展开就被关闭时直接结束，避免突然显示一帧完整窗口。
    if (transitions.has(w)) {
        stop(w);
        return;
    }
    if (!eligible(w, role)) return;

    // 2. 关闭时任务可能已消失，在当前位置收缩。对话框不借用父窗口的图标。
    if (role === Effect.WindowClosedGrabRole) {
        const state = {role};
        transitions.set(w, state);
        play(w, state, null);
        return;
    }
    const state = {role, pending: true, started: Date.now()};
    transitions.set(w, state);
    w.minimizedChanged.connect(stop);
    w.windowStartUserMovedResized.connect(stop);
    if (w.dialog || w.skipSwitcher) play(w, state, null);
    else openFrame(w, state);
}

/**
 * 离开当前桌面或锁屏时丢弃未完成的启动与关闭效果。
 */
function reset() {
    for (const w of transitions.keys()) stop(w);
}

effects.windowAdded.connect(w => start(w, Effect.WindowAddedGrabRole));
effects.windowClosed.connect(w => start(w, Effect.WindowClosedGrabRole));
effects.windowDataChanged.connect((w, role) => {
    if (transitions.get(w)?.role === role && effect.isGrabbed(w, role)) stop(w);
});
effect.animationEnded.connect(w => {
    const state = transitions.get(w);
    if (state?.pending && eligible(w, state.role)) openFrame(w, state);
    else finish(w, false);
});
effects.desktopChanged.connect(reset);
effects.screenRemoved.connect(reset);
effects.screenAboutToLock.connect(reset);
effects.tabBoxAdded.connect(reset);
