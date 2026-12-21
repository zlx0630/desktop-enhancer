import { strict as assert } from "node:assert";
import { readFileSync } from "node:fs";
import test from "node:test";
import { runInNewContext } from "node:vm";

/**
 * 运行实际特效入口，只模拟 KWin 的信号、屏幕、动画编号和计时。
 */
const source = readFileSync(new URL("../effects/screenpass/contents/code/main.js", import.meta.url), "utf8");

/**
 * @return 供特效订阅并由测试触发的 KWin 信号
 */
function signal() {
    const handlers = [];
    return {connect: fn => handlers.push(fn), emit: (...args) => handlers.forEach(fn => fn(...args))};
}

/**
 * @param x 屏幕左上角横坐标
 * @param y 屏幕左上角纵坐标
 * @return 逻辑尺寸为 1000×650 的屏幕
 */
function screen(x, y) {
    return {geometry: {x, y, width: 1000, height: 650}};
}

/**
 * @param output 初始所在屏幕
 * @return 带移动、隐藏、全屏和最小化信号的普通窗口
 */
function windowOn(output) {
    return {
        screen: output, visible: true, managed: true, normalWindow: true,
        geometry: {x: output.geometry.x + 120, y: output.geometry.y + 80, width: 600, height: 400},
        windowFrameGeometryChanged: signal(), windowStartUserMovedResized: signal(),
        windowFullScreenChanged: signal(), windowHiddenChanged: signal(), minimizedChanged: signal()
    };
}

/**
 * @param first 初始屏幕，同时作为虚拟桌面的左上角
 * @param second 相邻屏幕
 * @return 模拟的原生换屏操作、时钟和合成器调用记录
 */
function setup(first = screen(0, 0), second = screen(1000, 0)) {
    const win = windowOn(first);
    const effects = {
        activeWindow: win, stackingOrder: [win], animationTimeFactor: 1, virtualScreenGeometry: first.geometry,
        screenRemoved: signal(), screenAdded: signal(), virtualScreenGeometryChanged: signal(),
        hasActiveFullScreenEffectChanged: signal(), desktopChanged: signal(), screenAboutToLock: signal(),
        windowClosed: signal(), windowAdded: signal()
    };
    const effect = {animationEnded: signal(), configChanged: signal()};
    const clock = {ms: 1000};
    const animations = [];
    const cancelled = [];
    const targets = [];
    let id = 0;
    runInNewContext(source, {
        effects, effect, Date: {now: () => clock.ms},
        Effect: {Position: "position", Size: "size", Translation: "translation", Brightness: "brightness"},
        QEasingCurve: {InOutSine: "slide", SineCurve: "pulse"},
        animationTime: ms => ms * effects.animationTimeFactor,
        animate: options => {
            animations.push(options);
            return Array.from(options.animations || [options], () => ++id);
        },
        retarget: (handle, to, ms) => {
            targets.push([handle, to.value1, to.value2, ms]);
            return handle !== clock.expired;
        },
        cancel: ids => cancelled.push(...ids)
    });

    /**
     * KWin 先改变实际窗口，再通知脚本。脚本只能修改绘制效果。
     * @param output 新的窗口所属屏幕
     * @param frame 变更后的实际外框
     */
    function move(output, frame = windowOn(output).geometry) {
        const w = effects.activeWindow;
        const old = w.geometry;
        w.geometry = Object.freeze(frame);
        w.screen = output;
        w.windowFrameGeometryChanged.emit(w, old);
        assert.equal(w.geometry, frame);
        assert.equal(w.screen, output);
        assert.equal(effects.activeWindow, w);
    }
    return {first, second, win, effects, effect, clock, animations, targets, cancelled, move};
}

test("换屏以两端实际中心和尺寸为准，中间提亮，跟随系统动画倍率", () => {
    const f = setup();
    f.effects.animationTimeFactor = 2;
    f.move(f.second, {x: 1120, y: 32, width: 760, height: 500});
    assert.equal(f.animations.length, 1);
    const pass = f.animations[0];
    assert.equal(pass.window, f.win);
    assert.equal(pass.duration, 416);
    assert.equal(pass.curve, "slide");
    assert.equal(pass.keepAlive, false);
    assert.deepEqual(Array.from(pass.animations, a => a.type), ["position", "size", "brightness"]);
    const [position, size, pulse] = pass.animations;
    assert.deepEqual([position.from.value1, position.from.value2, position.to.value1, position.to.value2],
        [420, 280, 1500, 282]);
    assert.deepEqual([size.from.value1, size.from.value2, size.to.value1, size.to.value2], [600, 400, 760, 500]);
    assert.deepEqual([pulse.curve, pulse.from, pulse.to], ["pulse", 1, 1.065]);
});

test("负坐标纵向屏保持全局落点，连按和反向只重定位已有动画", () => {
    const f = setup(screen(-900, -650), screen(-900, 0));
    f.move(f.second);
    const [position, , offset] = f.animations[0].animations;
    assert.equal(offset.type, "translation");
    assert.deepEqual([position.from.value1 + offset.from.value1, position.from.value2 + offset.from.value2,
        position.to.value1 + offset.to.value1, position.to.value2 + offset.to.value2], [-480, -370, -480, 280]);
    f.clock.ms += 100;
    f.move(f.first);
    assert.deepEqual(f.targets, [[1, 420, 280, 165], [2, 600, 400, 165], [3, -900, -650, 165]]);
    f.clock.ms += 100;
    f.effect.animationEnded.emit(f.win, 0);
    f.move(f.second);
    assert.deepEqual(f.targets.slice(3), [[1, 420, 930, 165], [2, 600, 400, 165], [3, -900, -650, 165]]);
    assert.equal(f.animations.length, 1);
    for (let i = 0; i < 3; ++i) f.effect.animationEnded.emit(f.win, 0);
    f.effects.windowClosed.emit(f.win);
    assert.deepEqual(f.cancelled, []);
});

test("立即反向仍能完成一次提亮，第三块屏连续接力，Wayland 补交尺寸只占剩余时间", () => {
    const f = setup();
    f.move(f.second);
    f.clock.ms += 10;
    f.move(f.first);
    assert.deepEqual(f.targets, [[1, 420, 280, 198], [2, 600, 400, 198]]);
    const third = screen(2000, 0);
    f.clock.ms += 80;
    f.move(third);
    f.clock.ms += 45;
    f.move(third, {x: 2000, y: 40, width: 1000, height: 610});
    assert.deepEqual(f.targets.slice(2), [[1, 2420, 280, 165], [2, 600, 400, 165],
        [1, 2500, 345, 120], [2, 1000, 610, 120]]);
    assert.equal(f.animations.length, 1);
    assert.deepEqual(f.cancelled, []);
});

test("手动过界只提亮，沿边界来回抖动和松手时不重复播放", () => {
    const f = setup();
    f.win.move = true;
    f.win.windowStartUserMovedResized.emit(f.win);
    f.move(f.first, {x: 699, y: 80, width: 600, height: 400});
    f.move(f.second, {x: 701, y: 80, width: 600, height: 400});
    const pulse = f.animations[0];
    assert.deepEqual([pulse.type, pulse.from, pulse.to, pulse.curve, pulse.duration, pulse.keepAlive],
        ["brightness", 1, 1.05, "pulse", 170, false]);
    assert.equal(pulse.animations, undefined);
    f.clock.ms += 80;
    f.move(f.first, {x: 698, y: 80, width: 600, height: 400});
    f.clock.ms += 100;
    f.effect.animationEnded.emit(f.win, 0);
    f.move(f.second, {x: 702, y: 80, width: 600, height: 400});
    assert.equal(f.animations.length, 1);
    f.clock.ms += 301;
    f.move(f.first);
    f.win.move = false;
    f.move(f.first, {x: 0, y: 40, width: 500, height: 610});
    assert.equal(f.animations.length, 2);
    assert.equal(f.animations[1].type, "brightness");
    assert.deepEqual(f.targets, []);
});

test("同屏移动、单边放大、缩放拖动、禁用动画和不可见窗口不触发", () => {
    for (const arrange of [
        f => {f.win.resize = true;}, f => {f.win.minimized = true;}, f => {f.win.visible = false;},
        f => {f.win.fullScreen = true;}, f => {f.win.deleted = true;},
        f => {f.effects.animationTimeFactor = 0;}, f => {f.effects.hasActiveFullScreenEffect = true;},
        f => {f.win.geometry.width = 10;}, f => {f.first.geometry.x = 3000;}
    ]) {
        const f = setup();
        arrange(f);
        f.move(f.second);
        assert.equal(f.animations.length, 0, String(arrange));
    }
    const f = setup();
    f.move(f.first, {x: 680, y: 80, width: 600, height: 400});
    f.move(f.second, {x: 680, y: 80, width: 1100, height: 400});
    f.win.move = true;
    f.move(f.first);
    f.win.move = false;
    f.effects.activeWindow = null;
    f.win.screen = f.second;
    f.win.windowFrameGeometryChanged.emit(f.win, f.win.geometry);
    assert.equal(f.animations.length, 0);
});

test("临时弹窗不参与，新增普通窗口首次显示不播放，拔屏清除旧输出", () => {
    const f = setup();
    const popup = windowOn(f.first);
    popup.popupWindow = true;
    f.effects.windowAdded.emit(popup);
    f.effects.activeWindow = popup;
    f.move(f.second);
    const added = windowOn(f.first);
    f.effects.activeWindow = added;
    f.effects.stackingOrder.push(added);
    f.effects.windowAdded.emit(added);
    assert.equal(f.animations.length, 0);
    f.move(f.second);
    assert.equal(f.animations.length, 1);
    f.effects.screenRemoved.emit(f.second);
    Object.defineProperty(f.second, "geometry", {get: () => assert.fail("已拔出的屏幕不允许再读取")});
    f.move(f.first);
    assert.equal(f.animations.length, 1);
    assert.deepEqual(f.cancelled, [1, 2, 3]);
});

test("接入显示器时略过自动重排，稳定后从新屏幕正常移回", () => {
    const f = setup();
    f.effects.screenAdded.emit(f.second);
    f.clock.ms += 100;
    f.move(f.second);
    assert.equal(f.animations.length, 0);
    f.clock.ms += 150;
    f.move(f.first);
    assert.equal(f.animations.length, 1);
    const position = f.animations[0].animations[0];
    assert.deepEqual([position.from.value1, position.to.value1], [1420, 420]);
});

test("拖动、关闭、锁屏、换桌面、布局变化、禁用和改向失败只清理一次", () => {
    for (const interrupt of [
        f => f.win.windowStartUserMovedResized.emit(f.win),
        f => f.win.windowFullScreenChanged.emit(f.win), f => f.win.minimizedChanged.emit(f.win),
        f => f.win.windowHiddenChanged.emit(f.win), f => f.effects.windowClosed.emit(f.win),
        f => f.effects.screenAdded.emit(screen(2000, 0)), f => f.effects.virtualScreenGeometryChanged.emit(),
        f => f.effects.screenAboutToLock.emit(), f => f.effects.desktopChanged.emit(),
        f => f.effects.hasActiveFullScreenEffectChanged.emit(),
        f => {f.effects.animationTimeFactor = 0; f.effect.configChanged.emit();},
        f => {f.clock.expired = 2; f.move(f.first);}
    ]) {
        const f = setup();
        f.move(f.second);
        interrupt(f);
        f.effects.windowClosed.emit(f.win);
        assert.deepEqual(f.cancelled, [1, 2, 3], String(interrupt));
        assert.equal(f.animations.length, 1);
    }
});
