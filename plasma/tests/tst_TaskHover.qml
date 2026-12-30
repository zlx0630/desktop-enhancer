import QtQuick
import QtTest
import org.kde.kirigami as Kirigami
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel

Item {
    id: panel
    width: 300
    height: 40
    property int markerTop: -1

    // 模拟 Plasma 的任务容器，徽标与图标共享一个 Loader。
    component Task: MouseArea {
        id: task
        width: 36
        height: 36
        hoverEnabled: true
        property var model: ({IsActive: false})
        property QtObject tasksRoot: QtObject { property Item dragSource: null }
        property int clicks: 0
        onClicked: clicks++
        // 与 Plasma 一样，长按菜单和鼠标左键是两个独立的原生处理器。
        TapHandler { acceptedDevices: PointerDevice.TouchScreen; acceptedButtons: Qt.LeftButton }
        TapHandler { acceptedButtons: Qt.LeftButton }
        property alias icon: icon
        property alias badge: badge
        property alias frame: frame
        property alias groupArrow: groupArrow
        Item {
            id: groupArrow
            property string imagePath: "widgets/tasks"
            property string elementId: "group-expander-top"
            visible: !!task.model.IsGroupParent
        }
        Item {
            id: frame
            property string imagePath: "widgets/tasks"
            property string basePrefix: "normal"
            property bool isHovered: task.containsMouse
        }
        Loader {
            width: 22
            height: 22
            anchors.centerIn: parent
            active: false
            function adjustMargin() { return 0 }
            Kirigami.Icon { id: icon; anchors.fill: parent }
            Item { id: badge; width: 8; height: 8 }
        }
    }
    Item {
        id: tasks
        x: 20
        y: 2
        width: 108
        height: 36
        Task { id: first; model: ({IsActive: true}) }
        Task { id: second; x: 36 }
    }
    Component { id: extraTask; Task { x: 72 } }
    Panel.PanelMotion {
        id: motion
        taskList: tasks
        colorizer: null
        showingDesktop: false
    }
    TestCase {
        name: "TaskHover"
        when: windowShown

        function test_hoverAndClick() {
            const itemCount = tasks.children.length
            mouseMove(first, 18, 18)
            tryCompare(first.icon, "scale", 1.1)
            compare(first.frame.isHovered, false)
            compare(first.badge.scale, 1)
            compare(first.width, 36)
            compare(first.icon.width, 22)
            compare(tasks.children.length, itemCount)
            const glow = panel.children.find(c => c.objectName === "taskHoverGlow" && c.task === first)
            verify(!!glow && glow.visible)
            compare(glow.x, 20)
            compare(glow.accent, motion.Kirigami.Theme.highlightColor)
            // 按压只改变图标的视觉缩放和当前底片，徽标、点击范围与原生点击次数保持不变。
            const pill = findChild(panel, "taskFocusCapsule")
            mousePress(first, 18, 18)
            if (Kirigami.Units.shortDuration > 0) {
                tryVerify(() => first.icon.scale < 1)
                verify(pill.pressure > 0.8)
            } else {
                compare(pill.pressure, 0)
            }
            compare(first.badge.scale, 1)
            compare(first.width, 36)
            mouseRelease(first, 18, 18)
            compare(first.clicks, 1)
            tryCompare(pill, "pressure", 0)
            tryCompare(first.icon, "scale", 1.1)
            mouseMove(second, 18, 18)
            tryCompare(second.icon, "scale", 1.1)
            tryCompare(first.icon, "scale", 1)
            tryCompare(glow, "visible", false)
            motion.enabled = false
            tryCompare(second.icon, "scale", 1)
            tryCompare(second.frame, "isHovered", true)
            mouseMove(panel, 250, 18)
            tryCompare(second.frame, "isHovered", false)
            motion.enabled = true
        }

        function test_liquidFocus() {
            // 1. 选中底片的前缘先行、后缘跟上，拉伸不会移动任务本身。
            const pill = findChild(panel, "taskFocusCapsule")
            motion.localSurface = panel
            first.model = {IsActive: true}
            tryCompare(pill, "opacity", 1)
            tryCompare(pill, "x", 20)
            second.model = {IsActive: true}
            first.model = {IsActive: false}
            if (Kirigami.Units.shortDuration > 0) {
                tryVerify(() => pill.width > 39)
                verify(pill.glint > 0.33)
            } else {
                compare(pill.progress, 1)
                compare(pill.x, 56)
            }
            compare(second.x, 36)

            // 2. 动画中途折返必须从当前轮廓继续，最终对齐原来图标。
            const left = pill.x
            const span = pill.width
            const normalDuration = pill.slideDuration
            first.model = {IsActive: true}
            if (Kirigami.Units.shortDuration > 0) {
                fuzzyCompare(pill.x, left, 0.1)
                fuzzyCompare(pill.width, span, 0.1)
                verify(pill.slideDuration < normalDuration)
            }
            tryCompare(pill, "progress", 1)
            compare(pill.x, 20)
            compare(pill.width, 36)
            compare(second.width, 36)

            // 3. 一次跨过多枚图标时直接落在目标上，避免遮挡中间的任务。
            second.x = 180
            first.model = {IsActive: false}
            compare(pill.x, 200)
            compare(pill.width, 36)
            tryCompare(pill, "progress", 1)
            first.model = {IsActive: true}
            second.model = {IsActive: false}
            second.x = 36
            motion.localSurface = null
        }

        function test_statusMarks() {
            // 分段玻璃按本屏位置显示一个活动短线、两个后台运行点，图标与点击范围不动。
            const left = panel.children.find(c => c.objectName === "taskStatusMark" && c.x < 50)
            const right = panel.children.find(c => c.objectName === "taskStatusMark" && c.x > 50)
            verify(!!left && !!right)
            const clicks = first.clicks
            try {
                panel.markerTop = 32
                motion.localSurface = panel
                first.model = {IsWindow: true, IsActive: true}
                second.model = {IsGroupParent: true, ChildCount: 2}
                tryCompare(left, "visible", true)
                tryCompare(left, "width", 13)
                compare(left.y, 32)
                compare(first.frame.opacity, 0)
                compare(right.width, 3)
                compare(right.children[0].visible, true)
                compare(second.groupArrow.opacity, 0)
                const pos = left.mapToItem(panel, 4, 1)
                mouseClick(panel, pos.x, pos.y)
                compare(first.clicks, clicks + 1)
                // 连切或反向以当前状态为准，分组保持两段，显示桌面只保留运行点。
                for (let i = 0; i < 5; ++i) {
                    first.model = {IsWindow: true, IsActive: i % 2 !== 0}
                    second.model = {IsGroupParent: true, IsActive: i % 2 === 0}
                    wait(12)
                }
                tryCompare(left, "width", 3)
                tryCompare(right, "width", 6)
                compare(right.children[0].width, 6)
                motion.showingDesktop = true
                tryCompare(right, "width", 3)
                first.model = {IsWindow: true, IsMinimized: true}
                first.frame.basePrefix = "minimized"
                verify(left.visible && left.opacity < right.opacity)
                // 原生紧急提醒、固定启动器、拖动和卸载仍能恢复系统底图。
                first.frame.basePrefix = "attention"
                compare(first.frame.opacity, 1)
                verify(!left.visible)
                first.frame.basePrefix = "normal"
                first.model = {IsLauncher: true}
                verify(!left.visible)
                first.model = {IsWindow: true, IsStartup: true}
                verify(!left.visible)
                second.tasksRoot.dragSource = second
                compare(second.groupArrow.opacity, 1)
                compare(second.frame.opacity, 1)
                second.tasksRoot.dragSource = null
                verify(right.visible)
                panel.markerTop = -1
                compare(second.frame.opacity, 1)
                compare(second.groupArrow.opacity, 1)
            } finally {
                motion.showingDesktop = false
                panel.markerTop = -1
                motion.localSurface = null
                first.frame.basePrefix = "normal"
                second.tasksRoot.dragSource = null
                first.model = {IsActive: true}
                second.model = {IsActive: false}
                mouseMove(panel, 250, 18)
            }
        }

        function test_lampFeedback() {
            // 1. 非悬停时也能接住窗口，图标之外的徽标、位置和点击范围均不变。
            mouseMove(panel, 250, 18)
            const pill = findChild(panel, "taskFocusCapsule")
            first.model = {IsActive: false, IsMinimized: true}
            second.model = {IsActive: true}
            tryVerify(() => first.icon.scale < 0.99)
            verify(first.icon.scale >= 0.915)
            compare(first.badge.scale, 1)
            compare(first.width, 36)
            tryCompare(first.icon, "scale", 1)

            // 2. 先还原后激活，选中底图在原图标中心展开，不从上一个任务滑入。
            first.model = {IsActive: false, IsMinimized: false}
            second.model = {IsActive: false}
            first.model = {IsActive: true}
            tryVerify(() => pill.revealing && pill.spread < 1)
            compare(pill.x, 20)
            tryCompare(pill, "restoredTask", null)
            compare(pill.spread, 1)

            // 3. 快速反向时按压立即撤销，展示桌面不触发新反馈。
            first.model = {IsMinimized: true}
            tryVerify(() => first.icon.scale < 1)
            first.model = {IsActive: true}
            compare(first.icon.scale, 1)
            tryCompare(pill, "restoredTask", null)
            motion.showingDesktop = true
            first.model = {IsMinimized: true}
            first.model = {IsActive: true}
            compare(pill.restoredTask, null)
            motion.showingDesktop = false
        }

        function test_startupDragAndDetach() {
            first.model = {IsStartup: true}
            mouseMove(first, 18, 18)
            tryCompare(first, "containsMouse", true)
            compare(first.icon.scale, 1)
            first.model = {IsActive: true}
            tryCompare(first.icon, "scale", 1.1)
            first.tasksRoot.dragSource = first
            tryCompare(first.icon, "scale", 1)
            first.tasksRoot.dragSource = null
            tryCompare(first.icon, "scale", 1.1)
            motion.taskList = null
            tryCompare(first.icon, "scale", 1)
            tryCompare(first.frame, "isHovered", true)
            mouseMove(panel, 250, 18)
            motion.taskList = tasks
        }

        function test_taskListChanges() {
            mouseMove(first, 18, 18)
            tryCompare(first.icon, "scale", 1.1)
            const extra = createTemporaryObject(extraTask, tasks)
            verify(!!extra)
            // Qt 在下一次事件循环移除旧的委托。任务列表扩展时仍须保留原光标下的图标状态。
            tryVerify(() => panel.children.filter(c => c.objectName === "taskHoverGlow").length === 3)
            tryCompare(first.icon, "scale", 1.1)
            mouseMove(extra, 18, 18)
            tryCompare(extra.icon, "scale", 1.1)
            tryCompare(first.icon, "scale", 1)
            extra.destroy()
            tryCompare(tasks.children, "length", 2)
            mouseMove(first, 18, 18)
            mouseMove(second, 18, 18)
            mouseMove(first, 18, 18)
            tryCompare(first.icon, "scale", 1.1)
            tryCompare(second.icon, "scale", 1)
            tryVerify(() => panel.children.filter(c => c.objectName === "taskHoverGlow").length === 2)
            mouseMove(panel, 250, 18)
            tryCompare(first.icon, "scale", 1)
        }
    }
}
