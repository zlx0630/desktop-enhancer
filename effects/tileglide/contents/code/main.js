"use strict";

/**
 * 同屏最大化、还原与快捷键分屏的平滑形变。手动拖动/缩放和跨屏移动分别交给 draginset / screenpass。
 */
const running = new Map();
const lastScreen = new Map();

/**
 * KWin 将 Position 的负数视为禁用该轴，以虚拟桌面左上角为原点计算中心。
 * @param frame 窗口外框
 * @param origin 虚拟桌面原点
 * @return 非负中心坐标
 */
function center(frame, origin) {
    return {
        value1: frame.x + frame.width / 2 - origin.x,
        value2: frame.y + frame.height / 2 - origin.y
    };
}

/**
 * 停止指定窗口的变形动画并清理状态。
 * @param w 目标窗口
 */
function stop(w) {
    const state = running.get(w);
    if (!state) return;
    running.delete(w);
    cancel(state.ids);
}

/**
 * 离开桌面、切屏或锁屏时清空所有进行中的变形。
 */
function reset() {
    for (const w of running.keys()) stop(w);
}

/**
 * 响应窗口几何变化，仅对同屏的大幅程序化/快捷键位置或尺寸跳变播放补间。
 * @param w 目标窗口
 * @param old 变化前的外框
 */
function moved(w, old) {
    const previous = lastScreen.get(w);
    const current = w.screen;
    lastScreen.set(w, current);

    if (!previous || !current || previous !== current) {
        stop(w);
        return;
    }
    if (!old || w.move || w.resize || !w.visible || w.minimized || w.fullScreen || w.deleted
            || !w.onCurrentDesktop || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0) {
        stop(w);
        return;
    }

    const frame = w.geometry;
    if (!frame || Math.min(old.width, old.height, frame.width, frame.height) < 64) return;
    const delta = Math.max(
        Math.abs(frame.x - old.x),
        Math.abs(frame.y - old.y),
        Math.abs(frame.width - old.width),
        Math.abs(frame.height - old.height)
    );
    if (delta < 48) return;

    const origin = effects.virtualScreenGeometry;
    const duration = Math.max(1, Math.round(animationTime(160)));
    const animations = [
        {type: Effect.Position, from: center(old, origin), to: center(frame, origin)},
        {type: Effect.Size, from: {value1: old.width, value2: old.height},
            to: {value1: frame.width, value2: frame.height}}
    ];
    if (origin.x || origin.y) {
        const offset = {value1: origin.x, value2: origin.y};
        animations.push({type: Effect.Translation, from: offset, to: offset});
    }

    const state = running.get(w);
    if (state) {
        for (let i = 0; i < animations.length; ++i) {
            if (!retarget(state.ids[i], animations[i].to, duration)) {
                stop(w);
                const ids = animate({
                    window: w, duration, curve: QEasingCurve.OutQuint,
                    keepAlive: false, animations
                });
                running.set(w, {ids, remaining: ids.length});
                return;
            }
        }
        return;
    }

    const ids = animate({
        window: w, duration, curve: QEasingCurve.OutQuint,
        keepAlive: false, animations
    });
    running.set(w, {ids, remaining: ids.length});
}

/**
 * 订阅普通窗口的几何与打断信号。
 * @param w 被 KWin 管理的窗口
 */
function watch(w) {
    if (!w || w.deleted || !w.managed || !w.normalWindow || w.dock || w.popupWindow || w.lockScreen) return;
    if (lastScreen.has(w)) return;
    lastScreen.set(w, w.screen);
    w.windowFrameGeometryChanged.connect(moved);
    w.windowStartUserMovedResized.connect(stop);
    w.minimizedChanged.connect(stop);
}

effects.windowAdded.connect(watch);
effects.stackingOrder.forEach(watch);
effects.windowClosed.connect(w => {
    lastScreen.delete(w);
    stop(w);
});
effects.desktopChanged.connect(reset);
effects.screenRemoved.connect(removed => {
    reset();
    for (const [w, s] of lastScreen) {
        if (s === removed) lastScreen.delete(w);
    }
});
effects.screenAboutToLock.connect(reset);
effects.tabBoxAdded.connect(reset);
effect.animationEnded.connect(w => {
    const state = running.get(w);
    if (!state) return;
    if (--state.remaining <= 0) running.delete(w);
});
