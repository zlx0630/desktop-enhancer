import QtQuick
import QtTest
import org.kde.kirigami as Kirigami
import "../plasmoids/com.zlx.windowtitle/contents/ui" as Panel

Item {
    id: panel
    width: 300
    height: 40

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
        property alias icon: icon
        property alias badge: badge
        property alias frame: frame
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
            mouseClick(first, 18, 18)
            compare(first.clicks, 1)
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
