"use strict";

/**
 * 跳过锁屏、登出遮罩与启动闪屏，交由对应专用特效接管。
 */
const blacklist = [
    "ksmserver ksmserver",
    "ksmserver-logout-greeter ksmserver-logout-greeter",
    "kscreenlocker_greet kscreenlocker_greet",
    "ksplashqml ksplashqml"
];

/**
 * 仅记录本特效持有的菜单/提示动画，结束或被打断后立即释放模糊标记。
 */
const running = new Map();

function isKRunner(w) {
    return !!(w && w.windowClass && w.windowClass.startsWith("krunner "));
}

/**
 * 判断窗口是否属于右键菜单、下拉列表、提示气泡、KRunner 或轻量浮层。
 * @param w KWin 窗口
 * @return 可接管时返回真；输入法、锁屏和截图选区始终排除
 */
function isPopup(w) {
    if (!w || w.lockScreen || w.inputMethod || w.windowClass === "fcitx fcitx"
            || w.tag === "region-editor" || blacklist.indexOf(w.windowClass) !== -1) {
        return false;
    }
    if (isKRunner(w)) return true;
    if (w.popupWindow || w.outline) return true;
    if (!w.managed) return !w.utility;
    return !!(w.splash || w.toolbar || w.onScreenDisplay || w.appletPopup);
}

/**
 * 中等及以下尺寸的普通浮层叠加轻微缩放；边框指示器和超大闪屏只做淡入淡出。
 * @param w 目标浮层
 * @return 是否允许缩放变形
 */
function canScale(w) {
    if (w.outline || !w.geometry) return false;
    const minSide = Math.min(w.geometry.width, w.geometry.height);
    const maxSide = Math.max(w.geometry.width, w.geometry.height);
    return minSide >= 24 && maxSide <= 960;
}

/**
 * 清理指定窗口的临时模糊标记与动画记录。
 * @param w 目标窗口
 * @param interrupt 为真时主动取消仍在播放的动画
 */
function finish(w, interrupt) {
    const state = running.get(w);
    if (!state) return;
    running.delete(w);
    if (state.blur) w.setData(Effect.WindowForceBlurRole, null);
    if (interrupt) cancel(state.ids);
}

/**
 * 弹出菜单、提示与 KRunner：起手快、末段柔刹，KRunner 额外带 Spotlight 下滑落定。
 * @param w 新显示的窗口
 */
function openPopup(w) {
    if (effects.hasActiveFullScreenEffect || effects.animationTimeFactor === 0) return;
    if (!isPopup(w) || !w.visible) return;
    if (!effect.grab(w, Effect.WindowAddedGrabRole)) return;

    finish(w, true);
    const runner = isKRunner(w);
    const scale = runner || canScale(w);
    const animations = [
        {type: Effect.Opacity, from: 0.0, to: 1.0, curve: QEasingCurve.OutQuart}
    ];
    if (runner) {
        animations.push({type: Effect.Scale, from: 0.975, to: 1.0});
        animations.push({type: Effect.Translation, from: {value1: 0, value2: -10}, to: {value1: 0, value2: 0}});
    } else if (scale) {
        animations.push({type: Effect.Scale, from: 0.962, to: 1.0});
    }
    if (scale) w.setData(Effect.WindowForceBlurRole, true);

    const ids = animate({
        window: w,
        duration: Math.max(1, Math.round(animationTime(runner ? 140 : (scale ? 130 : 115)))),
        curve: scale ? QEasingCurve.OutQuint : QEasingCurve.OutQuart,
        keepAlive: false,
        animations
    });
    running.set(w, {ids, role: Effect.WindowAddedGrabRole, blur: scale});
}

/**
 * 关闭菜单、提示与 KRunner：90-95ms OutCubic 干脆收起，避免原生 600ms 拖尾。
 * @param w 正在关闭的窗口
 */
function closePopup(w) {
    if (effects.hasActiveFullScreenEffect || effects.animationTimeFactor === 0) return;
    if (!isPopup(w) || !w.visible || w.skipsCloseAnimation) return;
    if (!effect.grab(w, Effect.WindowClosedGrabRole)) return;

    finish(w, true);
    const runner = isKRunner(w);
    const scale = runner || canScale(w);
    const animations = [
        {type: Effect.Opacity, from: 1.0, to: 0.0}
    ];
    if (runner) {
        animations.push({type: Effect.Scale, from: 1.0, to: 0.98});
        animations.push({type: Effect.Translation, from: {value1: 0, value2: 0}, to: {value1: 0, value2: -6}});
    } else if (scale) {
        animations.push({type: Effect.Scale, from: 1.0, to: 0.975});
    }
    if (scale) w.setData(Effect.WindowForceBlurRole, true);

    const ids = animate({
        window: w,
        duration: Math.max(1, Math.round(animationTime(runner ? 95 : 90))),
        curve: QEasingCurve.OutCubic,
        keepAlive: true,
        animations
    });
    running.set(w, {ids, role: Effect.WindowClosedGrabRole, blur: scale});
}

/**
 * 会话或桌面状态变化时立即清空残留动画与模糊标记。
 */
function reset() {
    for (const w of running.keys()) finish(w, true);
}

effects.windowAdded.connect(openPopup);
effects.windowClosed.connect(closePopup);
effects.windowDataChanged.connect((w, role) => {
    const state = running.get(w);
    if (state && state.role === role && effect.isGrabbed(w, role)) finish(w, true);
});
effect.animationEnded.connect(w => finish(w, false));
effects.desktopChanged.connect(reset);
effects.screenAboutToLock.connect(reset);
effects.screenRemoved.connect(reset);
