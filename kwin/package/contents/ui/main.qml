import QtQuick
import org.kde.kwin
import "core" as Core

QtObject {
    id: root
    property Core.LayoutRules rules: Core.LayoutRules {}
    property Core.DesktopPower power: Core.DesktopPower {
        fullScreen: !!Workspace.activeWindow?.fullScreen
    }
    property CrossScreen cross: CrossScreen { rules: root.rules }
    property Tiles tiles: Tiles { rules: root.rules }

    /**
     * 每个普通窗口只注册一组信号，关闭时同时取消所有延迟处理。
     */
    property Component observer: Component {
        QtObject {
            id: monitor
            required property var win
            property Connections events: Connections {
                target: monitor.win
                function onTileChanged() { root.schedule(monitor.win) }
                function onMinimizedChanged() { root.schedule(monitor.win) }
                function onInteractiveMoveResizeFinished() { root.schedule(monitor.win) }
                function onDesktopsChanged() {
                    root.cross.desktopsChanged(monitor.win)
                    root.schedule(monitor.win)
                }
                function onOutputChanged() {
                    root.cross.moved(monitor.win)
                    root.schedule(monitor.win)
                }
                function onFrameGeometryChanged() {
                    if (monitor.win.tile) root.tiles.schedule()
                    else root.queueFit(monitor.win)
                }
                function onClosed() {
                    root.pending.delete(monitor.win)
                    root.cross.closed(monitor.win)
                    root.tiles.schedule()
                    monitor.destroy()
                }
            }
        }
    }

    /**
     * @param win 新窗口或脚本启动时已有的窗口
     */
    function watch(win) {
        // KWin 内部提示条也会触发窗口创建信号，不能让它参与自身的布局计算。
        if (win.normalWindow && !(win.skipSwitcher && !win.resourceClass)) {
            observer.createObject(root, {win})
            schedule(win)
        }
        if (win.resourceClass === "plasma-window-gaps") scan()
    }

    /**
     * @param win 在本屏实际工作区中检查的自由窗口
     */
    function fitWindow(win) {
        // 1. 移屏结束后重新读桌面与尺寸，不动全屏、最大化、分区和手动拖动中的窗口。
        if (!win || !win.output || win.deleted || !win.normalWindow || win.transient || win.fullScreen
                || win.maximizeMode !== 0 || win.tile || win.move || win.resize || win.minimized
                || !win.moveable || !win.resizeable) return
        const desktop = Workspace.currentDesktopForScreen(win.output)
        if (!desktop || (!win.onAllDesktops && !win.desktops.includes(desktop))) return

        // 2. Rust 校验超界量和应用最小尺寸，空矩形表示保留原位。
        const area = Workspace.clientArea(KWin.MaximizeArea, win.output, desktop)
        const target = rules.fit(win.frameGeometry, area, win.minSize)
        if (target.width > 0) win.frameGeometry = target
    }

    /**
     * 尚待校正的窗口，按对象去重。定时器触发前新事件只合并不延长等待。
     */
    property var pending: new Set()
    property Timer settle: Timer {
        interval: 180
        onTriggered: {
            const windows = Array.from(root.pending)
            root.pending.clear()
            windows.forEach(win => root.fitWindow(win))
        }
    }

    /**
     * @param win 等待尺寸提交的窗口
     */
    function queueFit(win) {
        if (!rules.fitMargins || !win.normalWindow || win.move || win.resize || win.tile) return
        pending.add(win)
        if (!settle.running) settle.start()
    }

    /**
     * @param win 可能影响窗口边距和分隔线的窗口
     */
    function schedule(win) {
        queueFit(win)
        tiles.schedule()
    }

    /**
     * 桌面切换、屏幕增减或留白服务建立预留区后，重新按各屏布局检查。
     */
    function scan() {
        Workspace.stackingOrder.forEach(win => root.queueFit(win))
        tiles.schedule()
    }

    property Connections events: Connections {
        target: Workspace
        function onWindowAdded(win) { root.watch(win) }
        function onWindowActivated() { root.tiles.schedule() }
        function onCurrentDesktopChanged() { root.scan() }
        function onScreensChanged() { root.scan() }
    }
    Component.onCompleted: Workspace.stackingOrder.forEach(win => root.watch(win))
}
