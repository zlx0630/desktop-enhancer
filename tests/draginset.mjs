import {strict as assert} from "node:assert";
import {readFileSync} from "node:fs";
import test from "node:test";
import {runInNewContext} from "node:vm";

/**
 * 执行实际特效入口，只替代合成器信号、动画编号与时钟。
 */
const source = readFileSync(new URL("../effects/draginset/contents/code/main.js", import.meta.url), "utf8");

/**
 * @return 可连接和触发的 KWin 信号
 */
function signal() {
    const handlers = [];
    return {connect: fn => handlers.push(fn), emit: (...args) => handlers.forEach(fn => fn(...args))};
}

/**
 * 指针抓在标题栏内，距窗口左边 100、上边 18 个逻辑像素。
 * @return 交互窗口、模拟信号、操作入口和合成器调用记录
 */
function setup() {
    const w = {normalWindow: true, managed: true, move: true, visible: true,
        geometry: Object.freeze({x: 80, y: 115, width: 320, height: 260})};
    for (const name of ["windowStartUserMovedResized", "windowStepUserMovedResized", "windowFinishUserMovedResized",
        "windowFullScreenChanged", "windowHiddenChanged", "minimizedChanged"]) w[name] = signal();
    const effect = {animationEnded: signal(), configChanged: signal()};
    const effects = {stackingOrder: [w], cursorPos: {x: 180, y: 133}, animationTimeFactor: 1};
    for (const name of ["windowAdded", "windowClosed", "screenAboutToLock", "screenRemoved",
        "desktopChanged", "hasActiveFullScreenEffectChanged"]) effects[name] = signal();
    const calls = [], cancelled = [], reversed = [], targets = [];
    let now = 1000;
    const play = spec => [calls.push(spec)];
    runInNewContext(source, {effect, effects, Date: {now: () => now}, QEasingCurve: {},
        Effect: {Top: 2, Scale: "scale", Rotation: "rotation", Translation: "translation", Backward: 1, TerminateAtSource: 1},
        animationTime: ms => Math.round(ms * effects.animationTimeFactor),
        set: play, animate: play, cancel: ids => cancelled.push(...ids),
        redirect: (ids, direction, flags) => !!reversed.push([ids[0], direction, flags]),
        retarget: (ids, to, ms) => !!targets.push([ids[0], to, ms])});

    /**
     * 模拟 KWin 已完成窗口移动，原生吸附时指针与边框的相对位置会改变。
     * @param x 指针横坐标
     * @param y 指针纵坐标
     * @param ms 本次移动前经过的毫秒数
     * @param overrides 原生吸附、尺寸变化等造成的实际外框差异
     */
    function move(x, y, ms = 20, overrides = {}) {
        now += ms;
        effects.cursorPos = Object.freeze({x, y});
        const frame = Object.freeze({...w.geometry, x: x - 100, y: y - 18, ...overrides});
        w.geometry = frame;
        w.windowStepUserMovedResized.emit(w, frame);
        assert.equal(w.geometry, frame);
        assert.deepEqual(effects.cursorPos, {x, y});
    }
    return {w, effect, effects, move, calls, cancelled, reversed, targets,
        start: () => w.windowStartUserMovedResized.emit(w),
        finish: () => w.windowFinishUserMovedResized.emit(w),
        ended: () => effect.animationEnded.emit(w, 0)};
}

test("水平拖动向同侧微倾，反向沿当前帧改向，停住和松手各自复位", () => {
    const t = setup();
    t.start();
    t.move(210, 133);
    assert.equal(t.calls[0].type, "scale");
    assert.equal(t.calls[0].to, 0.982);
    const tilt = t.calls[1];
    assert.equal(tilt.type, "rotation");
    assert.equal(tilt.axis, 2);
    assert.equal(tilt.sourceAnchor, 2);
    assert.equal(tilt.targetAnchor, 2);
    assert.equal(tilt.to, 1.3);
    t.move(180, 133);
    assert.deepEqual(t.targets, [[2, -1.3, 70]]);
    t.ended();
    assert.equal(t.calls[2].from, -1.3);
    assert.equal(t.calls[2].to, 0);
    t.ended();
    t.finish();
    assert.deepEqual(t.reversed, [[1, 1, 1]]);
    t.ended();
    t.effects.windowClosed.emit(t.w);
    assert.equal(t.cancelled.length, 0);
});

test("高回报率输入合并同向采样，放开时从当前角度回正，快速重抓取消未结束的动画", () => {
    const t = setup();
    t.start();
    for (let i = 1; i <= 100; i++) t.move(180 + i, 133, 1);
    assert.equal(t.calls.length, 2);
    assert.equal(t.targets.length, 2);
    t.finish();
    assert.deepEqual(t.targets.at(-1), [2, 0, 95]);
    t.start();
    assert.deepEqual(t.cancelled, [1, 2]);
    assert.equal(t.calls[2].type, "scale");
});

test("吸附只补偿最后八像素，沿边移动不重播，释放时移除临时平移", () => {
    const t = setup();
    t.start();
    t.move(343, 133);
    t.move(347, 133, 3, {x: 255});
    const snap = t.calls.at(-1);
    assert.equal(snap.type, "translation");
    assert.deepEqual([snap.from.value1, snap.from.value2, snap.to.value1, snap.to.value2], [-8, 0, 0, 0]);
    t.move(349, 153, 20, {x: 255});
    assert.equal(t.calls.filter(x => x.type === "translation").length, 1);
    t.finish();
    assert.deepEqual(t.cancelled, [3]);
    t.ended();
    t.ended();
    t.effects.windowClosed.emit(t.w);
    assert.deepEqual(t.cancelled, [3]);
});

test("竖直拖动和脱离最大化不会误倾斜，亚像素取整和大幅跳转不作为吸附", () => {
    const t = setup();
    t.start();
    t.move(180, 155, 21, {y: 137.5});
    t.move(180, 185, 25, {y: 210});
    assert.equal(t.calls.length, 1);
    t.move(180, 220, 20, {width: 1024, height: 640, x: 423});
    assert.deepEqual(t.cancelled, [1]);
    assert.equal(t.calls[1].type, "scale");
    t.move(180, 240, 20, {x: 423, y: 231});
    assert.equal(t.calls[2].from.value2, -9);
});

test("全屏、最小化、缩放、小窗和关闭系统动画时跳过，动画速度遵循系统设置", () => {
    for (const adjust of [
        t => {t.w.fullScreen = true;}, t => {t.w.minimized = true;}, t => {t.w.resize = true;},
        t => {t.w.geometry = {...t.w.geometry, width: 100};},
        t => {t.effects.animationTimeFactor = 0;}, t => {t.effects.hasActiveFullScreenEffect = true;}
    ]) {
        const t = setup();
        adjust(t);
        t.start();
        t.finish();
        assert.equal(t.calls.length, 0);
    }
    const t = setup();
    t.effects.animationTimeFactor = 2;
    t.w.geometry = {...t.w.geometry, width: 2560, height: 1600};
    t.start();
    t.move(275, 133);
    assert.equal(t.calls[0].duration, 230);
    assert.equal(t.calls[1].duration, 140);
    assert.ok(t.calls[1].to >= 0.4 && t.calls[1].to <= 0.65);
});

test("锁屏、换桌面、拔屏、窗口消失或重配都会释放所有分量，后续结束信号不起效", () => {
    for (const name of ["windowClosed", "windowFullScreenChanged", "windowHiddenChanged", "minimizedChanged",
        "screenAboutToLock", "desktopChanged", "screenRemoved", "hasActiveFullScreenEffectChanged", "configChanged"]) {
        const t = setup();
        t.start();
        t.move(220, 133);
        t.move(347, 133, 20, {x: 255});
        (t.effects[name] || t.w[name] || t.effect[name]).emit(t.w);
        t.finish();
        t.ended();
        assert.deepEqual(t.cancelled, [1, 2, 3]);
        assert.equal(t.reversed.length, 0);
        assert.equal(t.calls.length, 3);
    }
});
