"use strict";

// 只在普通窗口获得焦点时恢复亮度，不持续压暗另一块屏幕。
effects.windowActivated.connect(function (window) {
    if (!window || !window.normalWindow || window.minimized || window.fullScreen
            || window.popupWindow || window.lockScreen || effects.hasActiveFullScreenEffect) return;

    // 连续切换时取消上一次过渡，避免同一窗口叠加变暗。
    if (window.softFocusRise) cancel(window.softFocusRise);
    window.softFocusRise = animate({
        window: window,
        type: Effect.Brightness,
        duration: animationTime(150),
        curve: QEasingCurve.OutCubic,
        keepAlive: false,
        from: 0.955,
        to: 1.0
    });
});
