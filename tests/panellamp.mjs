import { strict as assert } from "node:assert";
import { readFileSync } from "node:fs";
import test from "node:test";
import { runInNewContext } from "node:vm";

/**
 * 直接运行项目中的 KWin 脚本，模拟信号，避免操作当前桌面的窗口。
 */
const source = readFileSync(new URL("../effects/panellamp/contents/code/main.js", import.meta.url), "utf8");
const QEasingCurve = {Linear: "Linear"};

/**
 * 模拟 KWin 信号并记录未释放的回调。
 * @return 支持连接、断开和触发的信号
 */
function signal() {
    const handlers = new Set();
    return {
        connect: fn => handlers.add(fn),
        disconnect: fn => handlers.delete(fn),
        emit: (...args) => handlers.forEach(fn => fn(...args)),
        count: () => handlers.size
    };
}

/**
 * 建立带顶部任务图标和两个重叠窗口的环境，支持负坐标屏幕。
 * @param x 屏幕左边缘横坐标
 * @return 窗口、输入事件和产生的动画记录
 */
function setup(x = 0) {
    const screen = {geometry: {x, y: 0, width: 1000, height: 650}};
    const panel = {dock: true, visible: true, screen, geometry: {x, y: 0, width: 1000, height: 40}};
    const target = {
        screen, visible: true, managed: true, normalWindow: true, onCurrentDesktop: true,
        iconGeometry: {x: x + 920, y: 4, width: 32, height: 32},
        geometry: {x: x + 100, y: 100, width: 600, height: 400},
        expandedGeometry: {x: x + 80, y: 80, width: 640, height: 440},
        minimizedChanged: signal(), windowFrameGeometryChanged: signal()
    };
    const cover = {...target, geometry: {...target.geometry, x: x + 180},
        minimizedChanged: signal(), windowFrameGeometryChanged: signal()};
    const effects = {
        activeWindow: cover, stackingOrder: [target, cover, panel], animationTimeFactor: 1,
        mouseChanged: signal(), windowAdded: signal(), windowActivated: signal(), tabBoxAdded: signal(),
        desktopChanged: signal(), screenRemoved: signal(), screenAboutToLock: signal(), windowClosed: signal()
    };
    const clock = {ms: 1000};
    const uniforms = {};
    const animations = [];
    const cancelled = [];
    let shaderId = 0;
    const effect = {
        addFragmentShader: () => ++shaderId, animationEnded: signal(),
        setUniform: (_, key, value) => {uniforms[key] = Array.from(value);}
    };
    runInNewContext(source, {
        Date: {now: () => clock.ms}, effects, effect, Effect: {}, QEasingCurve, animationTime: n => n,
        animate: options => [animations.push(options)], cancel: ids => cancelled.push(...ids)
    });
    const click = (px = x + 935, py = 22) => {
        const pos = {x: px, y: py};
        effects.mouseChanged.emit(pos, pos, 1, 0, 0);
        effects.mouseChanged.emit(pos, pos, 0, 1, 0);
    };
    return {clock, effects, effect, click, target, cover, uniforms, animations, cancelled};
}

test("左右屏上的同一相对位置产生相同路径，动画结束释放信号", () => {
    for (const x of [-1000, 0, 1000]) {
        const f = setup(x);
        f.click();
        f.effects.windowActivated.emit(f.target);
        assert.equal(f.animations.length, 1);
        assert.equal(f.animations[0].duration, 228);
        assert.equal(f.animations[0].curve, QEasingCurve.Linear);
        assert.equal(f.animations[0].window, f.target);
        assert.deepEqual(f.uniforms.sourceEdge, [840 / 872, 0, 32 / 872, 400 / 480]);
        assert.deepEqual(f.uniforms.targetRect, [0, 40 / 480, 640 / 872, 440 / 480]);
        f.effect.animationEnded.emit(f.target);
        assert.equal(f.target.minimizedChanged.count(), 1);
        assert.equal(f.target.windowFrameGeometryChanged.count(), 0);
    }
});

test("仅被遮挡且从同屏顶栏点击的任务触发展开", () => {
    for (const arrange of [
        () => {},
        f => f.click(150, 150),
        f => {f.click(); f.effects.tabBoxAdded.emit();},
        f => {f.click(); f.effects.desktopChanged.emit();},
        f => {f.target.minimized = true; f.click(); f.target.minimized = false;},
        f => {f.target.screen = {}; f.click();},
        f => {f.cover.geometry.x = 750; f.click();},
        f => {f.target.iconGeometry.width = 0; f.click();},
        f => {f.effects.animationTimeFactor = 0; f.click();},
        f => {f.click(); f.effects.windowActivated.emit(f.cover);}
    ]) {
        const f = setup();
        arrange(f);
        f.effects.windowActivated.emit(f.target);
        assert.equal(f.animations.length, 0, String(arrange));
    }
});

test("连续切换或最小化只中断一次当前动画", () => {
    const f = setup();
    f.click();
    f.effects.windowActivated.emit(f.target);
    f.effects.windowActivated.emit(f.cover);
    f.click();
    f.effects.windowActivated.emit(f.target);
    f.target.minimized = true;
    f.target.minimizedChanged.emit(f.target);
    f.effects.windowClosed.emit(f.target);
    assert.deepEqual(f.cancelled, [1, 2]);
    assert.equal(f.target.windowFrameGeometryChanged.count(), 0);
});

test("按距离计时，连点时上限为 210 毫秒，间隔达到 400 毫秒时恢复 250 毫秒上限", () => {
    const f = setup();
    f.target.iconGeometry.x = 384;
    for (const [gap, height, expected] of [
        [1000, 140, 208], [340, 140, 208], [399, 1650, 210], [400, 1650, 250]
    ]) {
        f.clock.ms += gap;
        f.target.geometry.height = height;
        f.target.expandedGeometry.height = height + 40;
        f.click(400, 22);
        f.effects.windowActivated.emit(f.target);
        assert.equal(f.animations.at(-1).duration, expected);
        f.effect.animationEnded.emit(f.target);
    }
});

/**
 * 模拟合成器事件顺序。最小化时窗口先不可见，随后焦点会交给其他窗口。
 * @param w 模拟窗口
 * @param minimized 新的最小化状态
 */
function setMinimized(w, minimized) {
    w.minimized = minimized;
    w.visible = !minimized;
    w.minimizedChanged.emit(w);
}

test("最小化、激活其他窗口、还原和重新聚焦只播放一对相反的动画", () => {
    const f = setup(-1000);
    setMinimized(f.target, true);
    f.effects.windowActivated.emit(f.cover);
    const edge = f.uniforms.sourceEdge;
    f.effect.animationEnded.emit(f.target);
    f.clock.ms += 500;
    f.click();
    setMinimized(f.target, false);
    f.effects.windowActivated.emit(f.target);
    assert.equal(f.animations.length, 2);
    const [fold, open] = f.animations.map(a => a.animations.at(-1));
    assert.ok(f.animations.every(a => a.curve === QEasingCurve.Linear));
    assert.equal(fold.uniform, "openness");
    assert.deepEqual([fold.from, fold.to, open.from, open.to], [1, 0, 0, 1]);
    assert.deepEqual(f.uniforms.sourceEdge, edge);
    assert.equal(fold.fragmentShader, open.fragmentShader);
    assert.deepEqual(f.cancelled, []);
});

test("连续反向时按未完成的展开比例继续，同时收起另一个窗口不串位", () => {
    const f = setup();
    setMinimized(f.target, true);
    f.clock.ms += f.animations[0].duration / 2;
    setMinimized(f.target, false);
    assert.deepEqual(f.cancelled, [1]);
    assert.equal(f.animations[1].animations.at(-1).from, 0.5);
    assert.equal(f.animations[1].duration, 105);
    setMinimized(f.cover, true);
    assert.notEqual(f.animations[1].animations.at(-1).fragmentShader,
        f.animations[2].animations.at(-1).fragmentShader);
    f.effects.windowClosed.emit(f.cover);
    assert.deepEqual(f.cancelled, [1, 3]);
    f.effect.animationEnded.emit(f.target);
    assert.equal(f.target.windowFrameGeometryChanged.count(), 0);
});

test("连续两次反向沿用上一次的起点和时间进度", () => {
    const f = setup();
    setMinimized(f.target, true);
    f.clock.ms += f.animations[0].duration / 3;
    setMinimized(f.target, false);
    f.clock.ms += f.animations[1].duration / 3;
    setMinimized(f.target, true);
    const fold = f.animations[2];
    // 收起三分之一后还原剩余差值的三分之一，展开度为 2/3 + 1/9。
    assert.ok(Math.abs(fold.animations.at(-1).from - 7 / 9) < 1e-9);
    assert.equal(fold.animations.at(-1).to, 0);
    assert.equal(fold.duration, 163);
    assert.deepEqual(f.cancelled, [1, 2]);
});

test("按可见窗口高度逐行收起，阴影厚度不影响底边到达图标的时刻", () => {
    for (const [top, shadow] of [[100, 0], [100, 36], [40, 24], [0, 20], [500, 15]]) {
        const f = setup();
        f.target.geometry.y = top;
        f.target.expandedGeometry.y = top - shadow;
        f.target.expandedGeometry.height = 400 + 2 * shadow;
        setMinimized(f.target, true);
        const [span, end] = f.uniforms.travel;
        const height = Math.min(400, top + 400 - 40);
        const box = f.target.expandedGeometry;
        assert.equal(f.uniforms.sourceEdge[3], height / (box.y + box.height - Math.min(box.y, 40)));
        assert.equal(span, (top + 400 - 40) / height);
        assert.ok(Math.abs((span + 1) * end ** 4 - span) < 1e-9);
    }
});

test("只有阴影露出顶栏下沿时跳过动画", () => {
    const f = setup();
    f.target.geometry.y = -360;
    f.target.expandedGeometry.y = -380;
    setMinimized(f.target, true);
    assert.equal(f.animations.length, 0);
});

test("新增窗口不自动播放，缺少图标或旧图标留在另一屏时收向本屏顶栏中央", () => {
    for (const icon of [{x: 0, y: 0, width: 0, height: 0}, {x: 110, y: 4, width: 32, height: 32}]) {
        const f = setup(1000);
        const w = {...f.target, iconGeometry: icon, minimizedChanged: signal()};
        f.effects.windowAdded.emit(w);
        assert.equal(f.animations.length, 0);
        setMinimized(w, true);
        assert.deepEqual(f.uniforms.sourceEdge, [404 / 640, 0, 32 / 640, 400 / 480]);
        f.effects.desktopChanged.emit();
        assert.deepEqual(f.cancelled, [1]);
    }
});
