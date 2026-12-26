import QtQuick
import QtQuick.Window as W
import org.kde.kwin
import org.kde.kirigami as Kirigami
import "core" as Core

QtObject {
    id: root
    required property Core.LayoutRules rules
    /**
     * 最近一次布局与指针采样的可见分隔线、目标位置和可释放的提示窗口。
     */
    property var seams: []
    property var activeSeam: null
    property var hint: null

    /**
     * 只响应窗口与布局事件，不轮询。等待 KWin 先提交平铺后的实际窗口位置。
     */
    function schedule() {
        if (rules.tiling && !settle.running) settle.start()
    }

    /**
     * 从各屏当前桌面收集窗口，保留堆叠顺序供 Rust 检测遮挡。
     */
    function refresh() {
        // 1. 只同步默认间距及上次受管间距，手动设置的其他值保持不变。
        const stack = []
        const screens = Workspace.screens
        for (const win of Workspace.stackingOrder) {
            if (!win.output || win.minimized || win.deleted || !win.normalWindow
                    || (win.skipSwitcher && !win.resourceClass)
                    || (!win.onAllDesktops && !win.desktops.includes(Workspace.currentDesktopForScreen(win.output)))) continue
            const tiled = !!win.tile && !win.move && !win.resize && !win.fullScreen && win.maximizeMode === 0
            if (tiled) {
                let tree = win.tile
                while (tree.parent) tree = tree.parent
                const next = rules.padding(tree.padding)
                if (next !== tree.padding) tree.padding = next
            }
            stack.push({area: win.frameGeometry, output: screens.indexOf(win.output), tiled})
        }
        // 2. 布局变化后立即校正提示条，即使指针未动也能清除失效分隔线。
        seams = rules.refresh(stack)
        updateHandle()
    }

    /**
     * 命中分隔线才创建提示条，不抢焦点、不接收鼠标事件。
     */
    function updateHandle() {
        // 1. 同步检查会替代已排队的鼠标采样。
        pointerSample.stop()
        const index = rules.hit(Workspace.cursorPos)
        if (index < 0) {
            if (hint) {
                hint.destroy()
                hint = null
            }
            return
        }
        // 2. 同一条分隔线上移动时不更新提示窗口。
        if (hint && activeSeam === seams[index]) return
        activeSeam = seams[index]
        if (!hint && !Workspace.isEffectActive("overview") && !Workspace.isEffectActive("tileseditor")) {
            hint = handle.createObject(root)
        }
    }
    property Component handle: Component {
        W.Window {
            id: handleWindow
            /**
             * 提示条从中心圆点展开的可见长度，单位为逻辑像素。窗口边界与命中范围保持不变
             */
            property real length: 42
            flags: Qt.BypassWindowManagerHint | Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
            color: "transparent"
            width: root.activeSeam.vertical ? 4 : 42
            height: root.activeSeam.vertical ? 42 : 4
            x: root.activeSeam.x - width / 2
            y: root.activeSeam.y - height / 2
            transientParent: null
            visible: true
            Rectangle {
                anchors.centerIn: parent
                width: root.activeSeam.vertical ? 4 : handleWindow.length
                height: root.activeSeam.vertical ? handleWindow.length : 4
                radius: 2
                color: "#e4f5f7f8"
                border.color: "#43000000"
            }
            // 每次命中新分隔线只播放一次，窗口销毁时一并停止。
            NumberAnimation on length {
                from: 4
                to: 42
                duration: Math.round(Kirigami.Units.shortDuration * 1.3)
                easing.type: Easing.OutCubic
                running: duration > 0
            }
        }
    }
    property Timer settle: Timer {
        interval: 75
        onTriggered: root.refresh()
    }
    /**
     * 仅在移动时合并 8 毫秒内的指针事件，持续移动也能及时显示提示。
     */
    property Timer pointerSample: Timer {
        interval: 8
        onTriggered: root.updateHandle()
    }
    property Connections pointer: Connections {
        target: root.seams.length ? Workspace : null
        function onCursorPosChanged() {
            if (!root.pointerSample.running) root.pointerSample.start()
        }
    }
}
