"use strict";

/**
 * 本机的脚本引擎没有导出 Effect.ZAxis。Qt::ZAxis 枚举值 2 表示在屏幕平面内旋转。
 */
const zAxis = 2;

/**
 * 拖动开始时保存抓取点、方向采样和动画编号，松手后的回正结束或交互被打断时删除。
 */
const motions = new Map();

/**
 * 中止当前窗口的全部变形，避免最小化、关闭或下一次拖动叠加上一次的余量。
 * @param w 被接管的窗口
 */
function stop(w) {
    const state = motions.get(w);
    if (!state) return;
    motions.delete(w);
    cancel(state.scale);
    if (state.tilt) cancel(state.tilt);
    if (state.snap) cancel(state.snap);
}

/**
 * 切换桌面、锁屏和拔掉显示器都会使原来的抓取点失效。
 */
function reset() {
    for (const w of motions.keys()) stop(w);
}

/**
 * 仅在普通窗口移动时保留微缩。拖动和调整尺寸共用开始信号。
 * @param w 由 KWin 开始交互的窗口
 */
function beginInset(w) {
    // 1. 快速再次抓取窗口时先清理松手动画，调整尺寸和关闭系统动画时直接交还原生处理。
    stop(w);
    const frame = w.geometry;
    const side = Math.min(frame.width, frame.height);
    if (!w.move || w.resize || w.fullScreen || w.minimized || w.deleted || !w.visible || side < 180
            || effects.hasActiveFullScreenEffect || effects.animationTimeFactor === 0) return;

    // 2. 只变换合成画面。记录指针相对窗口的初始偏移，以便辨认原生吸附产生的短距离跳变。
    const point = effects.cursorPos;
    const scale = set({window: w, type: Effect.Scale, from: 1, to: 1 - Math.min(0.018, 12 / side),
        duration: animationTime(115), curve: QEasingCurve.OutCubic, keepAlive: false});
    motions.set(w, {scale, tilt: null, angle: 0, snap: null, remaining: 0, sampleInterval: Math.min(40, animationTime(45)),
        sampleX: point.x, sampled: Date.now(), x: frame.x, y: frame.y,
        grabX: point.x - frame.x, grabY: point.y - frame.y, width: frame.width, height: frame.height});
}

/**
 * 从标题栏中心倾斜，正负角分别让窗口下沿向左、向右滞后。只保留一个旋转动画。
 * @param w 正在移动的窗口
 * @param state 当前手势
 * @param angle 目标角度，单位为度，零表示回正
 * @param from 上一段自然结束时的角度。中途变向由 KWin 计算实际起点
 */
function lean(w, state, angle, from = 0) {
    // 1. 合成器从上一帧的实际角度改向，连续反向时不会先跳回零度。
    const duration = animationTime(angle ? 70 : 95);
    state.angle = angle;
    if (state.tilt && retarget(state.tilt, angle, duration)) return;

    // 2. 首次出现有效横向位移才旋转，竖直拖动不增加旋转重绘。
    state.tilt = angle || from ? animate({window: w, type: Effect.Rotation, axis: zAxis,
        sourceAnchor: Effect.Top, targetAnchor: Effect.Top, from, to: angle,
        duration, curve: angle ? QEasingCurve.OutCubic : QEasingCurve.OutQuint, keepAlive: false}) : null;
}

/**
 * 识别当前轴偏离抓取点的吸附位移。停在同一条边、亚像素取整、布局跳转均不参与。
 * @param delta 窗口边缘本次实际移动的逻辑像素
 * @param offset 指针预期位置与原生吸附位置之差，单位为逻辑像素
 * @return 补偿起点，零表示无须缓动
 */
function snapOffset(delta, offset) {
    return delta * offset < 0 && Math.abs(offset) >= 2 && Math.abs(offset) <= 10 ? offset : 0;
}

/**
 * 仅在 KWin 提交移动时采样，保留原生指针跟随、窗口位置和边缘平铺。
 * @param w 交互窗口
 * @param frame 本次原生移动后的外框
 */
function step(w, frame) {
    const state = motions.get(w);
    if (!state || state.remaining) return;
    const point = effects.cursorPos;
    const now = Date.now();

    // 1. 从最大化或平铺拖出时重建抓取点，尺寸改变不能算成磁吸或甩动。
    if (frame.width !== state.width || frame.height !== state.height) {
        beginInset(w);
        return;
    }

    // 2. KWin 已经确定落点，短暂补回最后几像素再缓入。纵向沿边移动不会重复触发横向吸附。
    const dx = snapOffset(frame.x - state.x, point.x - state.grabX - frame.x);
    const dy = snapOffset(frame.y - state.y, point.y - state.grabY - frame.y);
    state.x = frame.x;
    state.y = frame.y;
    if (dx || dy) {
        if (state.snap) cancel(state.snap);
        state.snap = set({window: w, type: Effect.Translation, from: {value1: dx, value2: dy},
            to: {value1: 0, value2: 0}, duration: animationTime(75), curve: QEasingCurve.OutCubic, keepAlive: false});
    }

    // 3. 每次改向都会重置合成器时间线。同向移动至少留出约两帧插值，反向和吸附优先响应。
    const elapsed = now - state.sampled;
    const travel = point.x - state.sampleX;
    const interval = travel * state.angle > 0 ? state.sampleInterval : 14;
    if (elapsed >= 0 && elapsed < interval && !dx && !dy) return;
    state.sampled = now;
    state.sampleX = point.x;
    const speed = travel / Math.max(14, Math.min(elapsed, 65));
    const limit = Math.max(0.65, Math.min(1.30, 960 / Math.max(frame.width, frame.height)));
    const angle = dx || dy || Math.abs(speed) < 0.09 ? 0 : limit * Math.max(-1, Math.min(1, speed / 1.15));
    if (angle || state.angle) lean(w, state, angle);
}

/**
 * 释放或取消拖动时反向播放微缩，倾斜从当前帧回正。
 * @param w 结束交互的窗口
 */
function releaseInset(w) {
    const state = motions.get(w);
    if (!state || state.remaining) return;
    if (w.minimized || w.fullScreen || w.deleted || !w.visible) {
        stop(w);
        return;
    }

    // 1. 不延迟应用的实际落点，吸附补偿不再占用合成层。
    if (state.snap) cancel(state.snap);
    state.snap = null;
    if (state.angle) lean(w, state, 0);

    // 2. 逆向播放已走过的缩放进度，快速点放时也不会跳到完整微缩比例。
    state.remaining = state.tilt ? 2 : 1;
    if (!redirect(state.scale, Effect.Backward, Effect.TerminateAtSource)) stop(w);
}

/**
 * 保持微缩和吸附的 set 动画不会在到达终点时发结束信号。松手前只有旋转会自然结束。
 * @param w 本次动画所属窗口
 */
function ended(w) {
    const state = motions.get(w);
    if (!state) return;
    // 1. KWin 6.8 的脚本结束信号不区分属性，松手后按尚未结束的分量数释放状态。
    if (state.remaining) {
        if (--state.remaining === 0) motions.delete(w);
        return;
    }
    // 2. 停住鼠标仍按住标题栏时主动回正。回正后不再重绘，直到下一次移动。
    state.tilt = null;
    if (state.angle) lean(w, state, 0, state.angle);
}

/**
 * 跟踪原生交互信号，跳过桌面、面板、锁屏等非普通窗口。
 * @param w 已存在或新建的窗口
 */
function watch(w) {
    if (!w.normalWindow || !w.managed || w.popupWindow || w.lockScreen) return;
    w.windowStartUserMovedResized.connect(beginInset);
    w.windowStepUserMovedResized.connect(step);
    w.windowFinishUserMovedResized.connect(releaseInset);
    w.windowFullScreenChanged.connect(stop);
    w.windowHiddenChanged.connect(stop);
    w.minimizedChanged.connect(stop);
}
effects.windowAdded.connect(watch);
effects.windowClosed.connect(stop);
effects.screenAboutToLock.connect(reset);
effects.screenRemoved.connect(reset);
effects.desktopChanged.connect(reset);
effects.hasActiveFullScreenEffectChanged.connect(reset);
effect.configChanged.connect(reset);
effect.animationEnded.connect(ended);
for (const w of effects.stackingOrder) watch(w);
