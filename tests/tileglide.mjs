import {strict as assert} from "node:assert";
import {readFileSync} from "node:fs";
import test from "node:test";
import {runInNewContext} from "node:vm";

const source = readFileSync(new URL("../effects/tileglide/contents/code/main.js", import.meta.url), "utf8");

function signal() {
    const handlers = new Set();
    return {
        connect: fn => handlers.add(fn),
        disconnect: fn => handlers.delete(fn),
        emit: (...args) => [...handlers].forEach(fn => fn(...args))
    };
}

function setup(origin = {x: 0, y: 0}) {
    const calls = [], cancelled = [], targets = [];
    const screen = {geometry: {x: 0, y: 0, width: 1920, height: 1080}};
    const effects = {
        animationTimeFactor: 1,
        hasActiveFullScreenEffect: false,
        virtualScreenGeometry: origin,
        stackingOrder: []
    };
    for (const name of ["windowAdded", "windowClosed", "desktopChanged", "screenRemoved",
        "screenAboutToLock", "tabBoxAdded"]) effects[name] = signal();
    const effect = {animationEnded: signal()};
    const QEasingCurve = {OutQuint: "OutQuint"};
    const Effect = {Position: "pos", Size: "size", Translation: "trans"};
    runInNewContext(source, {
        effects, effect, Effect, QEasingCurve,
        animationTime: ms => ms * effects.animationTimeFactor,
        animate: spec => spec.animations.map(() => calls.push(spec)),
        retarget: (id, to, duration) => { targets.push({id, to, duration}); return true; },
        cancel: ids => cancelled.push(...ids)
    });
    const makeWindow = (geo = {x: 200, y: 150, width: 800, height: 600}) => {
        const w = {
            managed: true, normalWindow: true, visible: true, onCurrentDesktop: true,
            move: false, resize: false, minimized: false, fullScreen: false, deleted: false,
            screen, geometry: geo,
            windowFrameGeometryChanged: signal(),
            windowStartUserMovedResized: signal(),
            minimizedChanged: signal()
        };
        effects.windowAdded.emit(w);
        return w;
    };
    return {effects, effect, screen, makeWindow, calls, cancelled, targets};
}

test("最大化与还原平滑补间位置和尺寸，非零虚拟原点附带平移", () => {
    const t = setup({x: -100, y: -50});
    const w = t.makeWindow({x: 200, y: 150, width: 800, height: 600});
    const old = w.geometry;
    w.geometry = {x: 0, y: 40, width: 1920, height: 1040};
    w.windowFrameGeometryChanged.emit(w, old);
    assert.equal(t.calls.length, 3);
    const spec = t.calls[0];
    assert.equal(spec.duration, 160);
    assert.equal(spec.curve, "OutQuint");
    assert.deepEqual({...spec.animations[0].from}, {value1: 700, value2: 500});
    assert.deepEqual({...spec.animations[0].to}, {value1: 1060, value2: 610});
    assert.deepEqual({...spec.animations[1].to}, {value1: 1920, value2: 1040});
    assert.deepEqual({...spec.animations[2].to}, {value1: -100, value2: -50});
    t.effect.animationEnded.emit(w);
    t.effect.animationEnded.emit(w);
    t.effect.animationEnded.emit(w);
    assert.equal(t.cancelled.length, 0);
});

test("连续快捷键分屏在原地改向而不重复取消重启", () => {
    const t = setup();
    const w = t.makeWindow();
    const first = w.geometry;
    w.geometry = {x: 0, y: 40, width: 960, height: 1040};
    w.windowFrameGeometryChanged.emit(w, first);
    const second = w.geometry;
    w.geometry = {x: 960, y: 40, width: 960, height: 1040};
    w.windowFrameGeometryChanged.emit(w, second);
    assert.equal(t.calls.length, 2);
    assert.equal(t.cancelled.length, 0);
    assert.equal(t.targets.length, 2);
    assert.deepEqual({...t.targets[0].to}, {value1: 1440, value2: 560});
});

test("忽略手动拖动、微调、跨屏、全屏和禁用动画，中断时清理", () => {
    const t = setup();
    const w = t.makeWindow();
    const old = w.geometry;
    // 微调 (<48px)
    w.geometry = {...old, x: old.x + 20};
    w.windowFrameGeometryChanged.emit(w, old);
    // 手动拖动/缩放
    w.move = true;
    w.geometry = {x: 0, y: 40, width: 960, height: 1040};
    w.windowFrameGeometryChanged.emit(w, old);
    w.move = false;
    // 跨屏（交由 screenpass）
    w.screen = {geometry: {x: 1920, y: 0, width: 1920, height: 1080}};
    w.windowFrameGeometryChanged.emit(w, old);
    assert.equal(t.calls.length, 0);
    // 正常同屏跳变后再被手动抓取打断
    const prev = w.geometry;
    w.geometry = {x: 1920, y: 40, width: 1920, height: 1040};
    w.windowFrameGeometryChanged.emit(w, prev);
    assert.equal(t.calls.length, 2);
    w.windowStartUserMovedResized.emit(w);
    assert.deepEqual(t.cancelled, [1, 2]);
});
