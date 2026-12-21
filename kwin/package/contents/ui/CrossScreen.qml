import QtQuick
import org.kde.kwin
import org.kde.plasma.workspace.dbus as DBus
import "core" as Core

DBus.SignalWatcher {
    id: root
    required property Core.LayoutRules rules
    busType: DBus.BusType.Session
    service: "org.kde.kglobalaccel"
    path: "/component/kwin"
    iface: "org.kde.kglobalaccel.Component"

    /**
     * 同一焦点窗口下配对快捷键和换屏信号，支持任一先到。
     */
    readonly property var focusedWindow: Workspace.activeWindow
    property bool shortcutSeen: false
    property bool screenChanged: false
    onFocusedWindowChanged: {
        clearPending()
        if (raised && raised.window !== focusedWindow) cancelRaise()
    }
    property Timer expiry: Timer {
        interval: 5000
        onTriggered: root.clearPending()
    }
    /**
     * 最大化窗口等待 Wayland 提交新尺寸期间，保存两屏及源、目标桌面。
     */
    property var transfer: null
    property Timer deadline: Timer {
        interval: 5000
        onTriggered: root.finishTransfer()
    }
    property DBusCall centerPointer: DBusCall {
        service: root.service
        path: root.path
        dbusInterface: root.iface
        method: "invokeShortcut"
        arguments: ["MoveMouseToFocus"]
    }

    /**
     * 焦点改变或配对超时后放弃本次指针跟随。
     */
    function clearPending() {
        shortcutSeen = false
        screenChanged = false
        expiry.stop()
    }

    /**
     * @param w 桌面归属刚变化的窗口，只有已分给另一屏的最大化窗口需临时保留源桌面
     */
    function desktopsChanged(w) {
        if (w !== focusedWindow || !shortcutSeen || screenChanged || transfer || !w || !w.output
                || w.minimized || w.move || w.resize || !w.normalWindow || w.onAllDesktops) return

        // 1. 目标输出唯一且窗口已经分配到其当前桌面时才介入。
        const other = Workspace.screens.find(screen => screen !== w.output)
        if (!other) return
        const source = Workspace.currentDesktopForScreen(w.output)
        const destination = Workspace.currentDesktopForScreen(other)
        if (!source || !destination || !rules.bridgeDesktops(Workspace.screens.length, w.maximizeMode === 3,
                w.desktops.length, source !== destination, w.desktops[0] === destination)) return

        // 2. 保留原桌面可见性，避免浏览器因不可见暂停提交目标屏尺寸。
        transfer = {window: w, from: w.output, to: other, source, destination}
        deadline.restart()
        w.desktops = [destination, source]
    }

    /**
     * 到达、超时或卸载时按实际输出恢复原有单桌面归属，用户主动更改时让出控制权。
     */
    function finishTransfer() {
        const move = transfer
        if (!move) return
        transfer = null
        deadline.stop()
        const w = move.window
        if (!w || w.deleted || !w.output || w.onAllDesktops || w.desktops.length !== 2
                || !w.desktops.includes(move.source) || !w.desktops.includes(move.destination)) return
        if (w.output === move.to) w.desktops = [move.destination]
        else if (w.output === move.from) w.desktops = [move.source]
    }

    /**
     * 只在收到快捷键和换屏两条信号后触发鼠标跟随。
     */
    function checkMove() {
        const w = focusedWindow
        if (!w || !w.output || w.minimized || w.move || w.resize || Workspace.screens.length < 2) {
            clearPending()
            return
        }
        if (shortcutSeen && screenChanged) {
            clearPending()
            if (rules.followPointer) centerPointer.call()
        } else {
            desktopsChanged(w)
            expiry.restart()
        }
    }

    function dbusglobalShortcutPressed(component, action, timestamp) {
        const name = String(action)
        if (String(component) === "kwin" &&
                (name === "Window to Next Screen" || name === "Window to Previous Screen")) {
            shortcutSeen = true
            checkMove()
        }
    }
    function dbusglobalShortcutRepeated(component, action, timestamp) {
        dbusglobalShortcutPressed(component, action, timestamp)
    }
    function dbusglobalShortcutReleased(component, action, timestamp) {}

    /**
     * 跨屏后只短暂复核最近的活动窗口，避免重叠窗口延迟提交后遮住它。
     */
    property var raised: null
    property Timer settle: Timer {
        interval: 48
        onTriggered: root.verifyRaise()
    }

    /**
     * 窗口已失焦、关闭或复核完毕时停止处理。
     */
    function cancelRaise() {
        settle.stop()
        raised = null
    }

    /**
     * @param w 正在或刚刚跨屏的窗口
     * @return 用户没有手动拖动、缩放或设为置底时才允许抬高窗口
     */
    function eligible(w) {
        return w && w.active && focusedWindow === w && w.output && !w.deleted
                && !w.minimized && !w.keepBelow && !w.move && !w.resize
    }

    /**
     * @param w 切换输出的普通窗口，拖动不触发自动抬高
     */
    function moved(w) {
        // 1. 临时桌面归属独立于鼠标跟随，失焦时仍需清理。
        if (w === focusedWindow) {
            screenChanged = true
            checkMove()
        }
        if (transfer?.window === w) finishTransfer()

        // 2. KWin 处理原生跨屏动作，脚本仅补偿焦点窗口的层级。
        if (!rules.raiseOnMove || Workspace.screens.length < 2 || !eligible(w)) return
        raised = {window: w, output: w.output, first: true}
        Workspace.raiseWindow(w)
        settle.interval = 48
        settle.restart()
    }

    /**
     * 两次复核层级，每次重新检查焦点、屏幕、当前桌面和遮挡。
     */
    function verifyRaise() {
        // 1. 移屏后的异步尺寸提交可能晚于虚拟桌面切换。
        const move = raised
        if (!move || !eligible(move.window) || move.window.output !== move.output) {
            cancelRaise()
            return
        }
        const w = move.window
        const desktop = Workspace.currentDesktopForScreen(move.output)
        const stack = Workspace.stackingOrder
        const index = stack.indexOf(w)
        if (index >= 0 && (w.onAllDesktops || w.desktops.includes(desktop))) {
            for (let i = index + 1; i < stack.length; ++i) {
                const other = stack[i]
                if (other.output !== move.output || !other.normalWindow || other.minimized || other.keepAbove
                        || other.transientFor === w || (!other.onAllDesktops && !other.desktops.includes(desktop))) continue
                if (rules.overlaps(w.frameGeometry, other.frameGeometry)) {
                    Workspace.raiseWindow(w)
                    break
                }
            }
        }

        // 2. 仅再检查一次，避免常驻轮询。
        if (move.first) {
            move.first = false
            settle.interval = 160
            settle.restart()
        } else {
            cancelRaise()
        }
    }

    /**
     * @param w 已关闭的窗口，不再修改其桌面归属
     */
    function closed(w) {
        if (raised?.window === w) cancelRaise()
        if (transfer?.window === w) {
            deadline.stop()
            transfer = null
        }
    }
    Component.onDestruction: finishTransfer()
}
