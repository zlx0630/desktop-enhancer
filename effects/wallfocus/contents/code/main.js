"use strict";

const depth = effect.addFragmentShader(Effect.MapTexture, "depth.frag");

// 只在桌面和首个普通窗口之间过渡，不为被其他窗口挡住的壁纸持续绘制。
function transition(win) {
    if (!win.normalWindow || win.skipSwitcher || !win.managed || win.geometry.width < 120 || win.geometry.height < 100 || win.popupWindow || win.lockScreen || win.fullScreen
            || win.minimized || !win.screen || !win.onCurrentDesktop || effects.hasActiveFullScreenEffect
            || effects.animationTimeFactor === 0) return;

    // 1. 检查目标屏幕的当前桌面，避免同时唤醒另一块屏幕。
    let wallpaper = null;
    for (const other of effects.stackingOrder) {
        if (other === win || other.deleted || other.screen !== win.screen || !other.visible) continue;
        if (other.normalWindow && !other.skipSwitcher && other.managed && !other.popupWindow && other.geometry.width >= 120 && other.geometry.height >= 100) return;
        if (other.desktopWindow) wallpaper = other;
    }
    if (!wallpaper) return;

    // 2. 只在过渡期间采样壁纸，动画结束自动释放合成纹理。
    if (wallpaper.depthAnimation) cancel(wallpaper.depthAnimation);
    wallpaper.depthAnimation = animate({
        window: wallpaper, duration: animationTime(210), keepAlive: false,
        type: Effect.Shader, fragmentShader: depth, from: 0, to: 1
    });
}
effects.windowAdded.connect(transition);
effects.windowClosed.connect(transition);
