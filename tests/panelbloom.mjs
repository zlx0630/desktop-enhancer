import {strict as assert} from "node:assert";
import {readFileSync} from "node:fs";
import test from "node:test";
import {runInNewContext} from "node:vm";

const source = readFileSync(new URL("../effects/panelbloom/contents/code/main.js", import.meta.url), "utf8");

/**
 * 模拟两块错位的屏幕和一个被右边界挤向左侧的托盘弹窗。
 * @return 可推进时钟、改变指针和检查每次动画的独立 KWin 环境
 */
function setup() {
    const calls = [], cancelled = [];
    const signal = () => ({connect(fn) { this.emit = fn; }});
    const panels = [-1400, 0].map(x => ({
        dock: true, visible: true, screen: {geometry: {x, y: -200}},
        geometry: {x, y: -200, width: 1400, height: 40}
    }));
    const effects = {animationTimeFactor: 1, stackingOrder: panels, cursorPos: {x: -55, y: -180}};
    for (const name of ["windowAdded", "windowClosed", "windowDeleted", "desktopChanged", "screenRemoved",
        "screenAboutToLock"]) effects[name] = signal();
    const Effect = {WindowAddedGrabRole: 1, WindowClosedGrabRole: 2, WindowForceBlurRole: 3,
        Scale: 4, Translation: 5, Opacity: 6};
    const effect = {animationEnded: signal(), isGrabbed: (w, role) => w.taken === role,
        grab: (w, role, force) => force && !w.blocked};
    let now = 0;
    runInNewContext(source, {effects, effect, Effect, QEasingCurve: {}, Date: {now: () => now},
        animate: spec => [calls.push(spec)], animationTime: ms => ms * effects.animationTimeFactor,
        cancel: ids => cancelled.push(...ids)});
    const popup = (index = 0) => ({
        appletPopup: true, visible: true, windowClass: "plasmashell org.kde.plasmashell", screen: panels[index].screen,
        geometry: {x: panels[index].geometry.x + 944, y: -154, width: 448, height: 448},
        setData(key, value) { assert.equal(key, Effect.WindowForceBlurRole); this.forcedBlur = value; }
    });
    return {effects, effect, Effect, popup, calls, cancelled, advance: ms => now += ms};
}

test("托盘靠近边界时按点击位置展开，指针移开后仍按原点收回", () => {
    const {effects, effect, popup, calls} = setup();
    const w = popup();
    effects.windowAdded.emit(w);
    assert.equal(calls[0].duration, 180);
    const [scale, offset] = calls[0].animations;
    assert.ok(scale.from >= 0.92 && scale.from < 1 && scale.to === 1);
    assert.ok(Math.abs(offset.from.value1 - (-55 - (-456 + 224)) * (1 - scale.from)) < 1e-6);
    assert.ok(Math.abs(offset.from.value2 - (-160 - (-154 + 224)) * (1 - scale.from)) < 1e-6);
    assert.equal(w.forcedBlur, true);
    effect.animationEnded.emit(w);
    assert.equal(w.forcedBlur, null);
    effects.cursorPos = {x: 1350, y: 50};
    w.deleted = true;
    effects.windowClosed.emit(w);
    assert.equal(calls[1].duration, 115);
    assert.equal(calls[1].keepAlive, true);
    assert.deepEqual(calls[1].animations[1].to, offset.from);
    effect.animationEnded.emit(w);
    assert.equal(w.forcedBlur, null);
    effects.windowClosed.emit(w);
    assert.equal(calls.length, 2);
});

test("快速关闭接续当前比例，跨屏互不打断，同屏换图标时释放旧帧", () => {
    const {effects, popup, calls, cancelled, advance} = setup();
    const w = popup();
    effects.windowAdded.emit(w);
    advance(90);
    effects.windowClosed.emit(w);
    assert.equal(calls[1].animations[2].from, 0.96875);
    assert.equal(calls[1].duration, 111);
    assert.equal(calls[1].animations[0].from, 1 - (1 - calls[0].animations[0].from) * 0.03125);
    effects.windowAdded.emit(popup(1));
    assert.equal(calls[2].animations[1].from.value1, 0);
    assert.deepEqual(cancelled, [1]);
    effects.windowAdded.emit(popup());
    assert.deepEqual(cancelled, [1, 2]);
    assert.equal(w.forcedBlur, null);
    effects.screenAboutToLock.emit();
    assert.deepEqual(cancelled, [1, 2, 3, 4]);
});

test("大型日历按实际高度限制行程，保留系统动画速度", () => {
    const {effects, popup, calls} = setup();
    effects.animationTimeFactor = 0.5;
    const w = popup();
    w.geometry.height = 960;
    effects.windowAdded.emit(w);
    assert.equal(calls[0].duration, 90);
    assert.ok(Math.abs((1 - calls[0].animations[0].from) * (960 + 6) - 36) < 1e-6);
});

test("原生滑动、非顶栏、菜单、其他应用和关闭动画的会话都不接管", () => {
    const {effects, Effect, popup, calls} = setup();
    for (const props of [{taken: Effect.WindowClosedGrabRole}, {appletPopup: false}, {popupWindow: true},
        {windowClass: "test test"}, {visible: false}, {lockScreen: true}, {blocked: true}, {geometry: {x: -460,
            y: 352, width: 448, height: 448}}]) effects.windowAdded.emit({...popup(), ...props});
    effects.hasActiveFullScreenEffect = true;
    effects.windowAdded.emit(popup());
    effects.hasActiveFullScreenEffect = false;
    effects.animationTimeFactor = 0;
    effects.windowAdded.emit(popup());
    assert.equal(calls.length, 0);
});

test("中途锁屏、换桌面、移除屏幕或关闭动效时不留下弹窗快照", () => {
    for (const event of ["screenAboutToLock", "screenRemoved", "desktopChanged", "disable", "immediate"]) {
        const {effects, popup, calls, cancelled, advance} = setup();
        const w = popup();
        effects.windowAdded.emit(w);
        if (event !== "immediate") advance(65);
        if (event === "disable") effects.animationTimeFactor = 0;
        else if (effects[event]) effects[event].emit();
        effects.windowClosed.emit(w);
        assert.equal(w.forcedBlur, null);
        assert.deepEqual(cancelled, [1]);
        assert.equal(calls.length, 1);
    }
});
