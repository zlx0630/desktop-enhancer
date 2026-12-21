import {strict as assert} from "node:assert";
import {readFileSync} from "node:fs";
import test from "node:test";
import {runInNewContext} from "node:vm";

const source = readFileSync(new URL("../effects/appflow/contents/code/main.js", import.meta.url), "utf8");

/**
 * 模拟 Qt 信号，检查打断后是否残留窗口回调。
 * @return 支持连接、断开和发送的信号
 */
function signal() {
    const callbacks = new Set();
    return {
        connect: fn => callbacks.add(fn),
        disconnect: fn => assert.ok(callbacks.delete(fn)),
        emit: (...args) => [...callbacks].forEach(fn => fn(...args)),
        count: () => callbacks.size
    };
}

/**
 * 使用负坐标的副屏，图标位置由测试模拟面板异步发布。
 * @return 独立脚本环境和动画记录
 */
function setup() {
    const calls = [], cancelled = [];
    const effects = {animationTimeFactor: 1};
    for (const key of ["windowAdded", "windowClosed", "windowDataChanged", "desktopChanged",
        "screenRemoved", "screenAboutToLock", "tabBoxAdded"]) effects[key] = signal();
    const effect = {animationEnded: signal(), isGrabbed: (w, role) => w.grab === role};
    const Effect = {WindowAddedGrabRole: 1, WindowClosedGrabRole: 2, WindowForceBlurRole: 3,
        WindowForceBackgroundContrastRole: 4, Opacity: 5, Scale: 6, Translation: 7};
    let now = 100;
    runInNewContext(source, {effects, effect, Effect, QEasingCurve: {}, Date: {now: () => now},
        animate: spec => [calls.push(spec)], animationTime: t => t * effects.animationTimeFactor,
        cancel: ids => cancelled.push(...ids)});
    const window = () => ({
        visible: true, managed: true, normalWindow: true, onCurrentDesktop: true,
        screen: {geometry: {x: -1000, y: -200, width: 1000, height: 650}},
        geometry: {x: -850, y: -70, width: 600, height: 400},
        iconGeometry: {x: -195, y: -190, width: 30, height: 30},
        windowClass: "test test", minimizedChanged: signal(), windowStartUserMovedResized: signal(),
        data: new Map(), setData(k, v) { if (v === null) this.data.delete(k); else this.data.set(k, v); }
    });
    return {window, effects, effect, Effect, calls, cancelled, tick(w, ms) {
        now += ms;
        effect.animationEnded.emit(w, 0);
    }};
}

test("新窗口等待本屏坐标，按图标中心等比展开，结束后释放所有回调", () => {
    const {window, effects, Effect, calls, tick} = setup();
    const w = window();
    const icon = w.iconGeometry;
    w.iconGeometry = {width: 0, height: 0};
    effects.windowAdded.emit(w);
    assert.equal(calls[0].type, Effect.Opacity);
    assert.equal(calls[0].to, 0);
    tick(w, 15);
    w.iconGeometry = icon;
    tick(w, 16);
    const opening = calls.at(-1);
    assert.equal(opening.duration, 240);
    assert.equal(opening.keepAlive, false);
    const part = type => opening.animations.find(a => a.type === type);
    assert.equal(part(Effect.Scale).from, 0.05);
    assert.equal(part(Effect.Translation).from.value1, 370);
    assert.equal(part(Effect.Translation).from.value2, -305);
    assert.equal(part(Effect.Opacity).to, 1);
    tick(w, 240);
    assert.equal(w.data.size, 0);
    assert.equal(w.minimizedChanged.count() + w.windowStartUserMovedResized.count(), 0);
});

test("另一屏的旧坐标不会触发飞入，超时原位展开并跟随系统速度", () => {
    const {window, effects, calls, tick} = setup();
    effects.animationTimeFactor = 2;
    const w = window();
    w.iconGeometry.x = 60;
    effects.windowAdded.emit(w);
    tick(w, 55);
    assert.equal(calls.length, 2);
    assert.equal(calls[1].duration, 330);
    assert.equal(calls[1].animations.length, 2);
    assert.equal(calls[1].animations[0].from, 0.95);
});

test("关闭独立于任务图标，窗口快照只保留到淡出结束", () => {
    const {window, effects, calls, tick} = setup();
    const w = window();
    w.deleted = true;
    delete w.iconGeometry;
    effects.windowClosed.emit(w);
    assert.equal(calls[0].keepAlive, true);
    assert.equal(calls[0].duration, 145);
    assert.deepEqual(Array.from(calls[0].animations, a => a.to), [0.945, 0]);
    tick(w, 145);
    assert.equal(w.data.size, 0);
});

test("最小化和拖动中断展开，快速关闭不闪回，其他窗口保持独立", () => {
    const {window, effects, calls, cancelled} = setup();
    const a = window(), b = window(), c = window();
    for (const w of [a, b, c]) effects.windowAdded.emit(w);
    a.minimizedChanged.emit(a);
    assert.equal(a.data.size, 0);
    assert.equal(b.data.size, 2);
    b.windowStartUserMovedResized.emit(b);
    effects.windowClosed.emit(c);
    assert.deepEqual(cancelled, [1, 2, 3]);
    assert.equal(calls.length, 3);
    for (const w of [a, b, c]) assert.equal(w.minimizedChanged.count(), 0);
});

test("等待图标时切桌面、锁屏、切屏或呼出切换器立即取消", () => {
    for (const key of ["desktopChanged", "screenRemoved", "screenAboutToLock", "tabBoxAdded"]) {
        const {window, effects, calls, tick, cancelled} = setup();
        const w = window();
        w.iconGeometry.width = 0;
        effects.windowAdded.emit(w);
        effects[key].emit();
        tick(w, 35);
        assert.deepEqual(cancelled, [1]);
        assert.equal(calls.length, 1);
    }
});

test("菜单、全屏、锁屏、隐藏和已有专属动画的窗口不抢占", () => {
    const {window, effects, calls, Effect, cancelled} = setup();
    for (const flags of [{popupWindow: true}, {lockScreen: true}, {splash: true}, {dock: true},
        {minimized: true}, {visible: false}, {onCurrentDesktop: false}, {fullScreen: true},
        {grab: Effect.WindowAddedGrabRole}, {windowClass: "plasmashell org.kde.plasmashell"}])
        effects.windowAdded.emit({...window(), ...flags});
    effects.windowClosed.emit({...window(), skipsCloseAnimation: true});
    effects.animationTimeFactor = 0;
    effects.windowAdded.emit(window());
    effects.windowClosed.emit(window());
    assert.equal(calls.length, 0);
    effects.animationTimeFactor = 1;
    const w = window();
    effects.windowAdded.emit(w);
    w.grab = Effect.WindowAddedGrabRole;
    effects.windowDataChanged.emit(w, w.grab);
    assert.deepEqual(cancelled, [1]);
    assert.equal(w.data.size, 0);
});

test("对话框不借用父窗口图标，普通激活不重复触发启动", () => {
    const {window, effects, calls, tick} = setup();
    const w = {...window(), dialog: true, normalWindow: false};
    effects.windowAdded.emit(w);
    assert.equal(calls.length, 1);
    assert.equal(calls[0].animations.length, 2);
    tick(w, 165);
    assert.equal(w.data.size, 0);
    assert.equal(w.minimizedChanged.count(), 0);
    assert.equal(effects.windowActivated, undefined);
});
