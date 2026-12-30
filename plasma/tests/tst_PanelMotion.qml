import QtQuick
import QtTest
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel

Item {
    id: panel
    width: 300
    height: 40
    Item {
        id: tasks
        x: 20
        width: 80
        height: 40
        Item {
            id: first
            width: 40
            height: 40
            property var model: ({IsActive: true})
            Item {
                id: frame
                property string basePrefix: "focus"
                property string imagePath: "widgets/tasks"
                opacity: 0.75
            }
        }
        Item {
            id: second
            x: 40
            width: 38
            height: 40
            property var model: ({IsActive: false})
            Item {
                id: secondFrame
                property string basePrefix: "focus"
                property string imagePath: "widgets/tasks"
            }
        }
    }
    Item {
        id: style
        property bool editMode: false
        property var panelState: ({visibleWindows: true})
        property Item panelBgItem: Rectangle {
            property bool isPanel: true
            property bool cfgEnabled: true
            property var cfg: ({backgroundColor: {enabled: true, sourceType: 0, alpha: 0.86}})
            property var bgColorCfg: cfg.backgroundColor
            color: Qt.rgba(0.1, 0.2, 0.3, bgColorCfg.alpha)
        }
    }
    QtObject {
        id: snapshot
        property bool available: true
        property bool expanded: false
    }
    Panel.PanelMotion {
        id: glassMotion
        localSurface: panel
        localWindows: snapshot
        taskList: null
        colorizer: null
        showingDesktop: false
    }
    Panel.PanelMotion {
        id: motion
        taskList: tasks
        colorizer: style
        showingDesktop: false
    }
    TestCase {
        name: "PanelMotion"
        when: windowShown

        function test_glassTint() {
            // 三种本屏窗口状态都要让壁纸透过玻璃，不能继承旧面板的纯色底。
            compare(glassMotion.targetAlpha, 0.54)
            snapshot.expanded = true
            compare(glassMotion.targetAlpha, 0.59)
            glassMotion.showingDesktop = true
            compare(glassMotion.targetAlpha, 0.48)
            snapshot.available = false
            glassMotion.showingDesktop = false
            compare(glassMotion.targetAlpha, 0.48)
        }

        function test_focus() {
            const pill = findChild(panel, "taskFocusCapsule")
            verify(pill !== null)
            tryCompare(pill, "opacity", 1)
            compare(pill.x, 20)
            tryCompare(frame, "opacity", 0)
            compare(tasks.children.length, 2)
            first.model = {IsActive: false}
            second.model = {IsActive: true}
            tryCompare(pill, "x", 60)
            compare(pill.width, 38)
            tryCompare(secondFrame, "opacity", 0)
            tryCompare(frame, "opacity", 0.75)
            second.model = {IsActive: true, IsMinimized: true}
            tryCompare(pill, "opacity", 0)
            compare(pill.x, 60)
            tryCompare(secondFrame, "opacity", 1)
            first.model = {IsActive: true}
            tryCompare(pill, "opacity", 1)
            compare(pill.x, 20)
            motion.enabled = false
            tryCompare(frame, "opacity", 0.75)
            motion.enabled = true
        }

        function test_background() {
            tryVerify(() => motion.initialized)
            const bg = style.panelBgItem
            const original = bg.cfg.backgroundColor
            function checkAlpha(alpha) {
                tryVerify(() => Math.abs(bg.color.a - alpha) < 0.004, 1100)
                compare(original.alpha, 0.86)
            }
            checkAlpha(0.86)
            style.panelState = {visibleWindows: false}
            checkAlpha(0.68)
            style.panelState = {visibleWindows: true, maximized: true}
            checkAlpha(0.95)
            motion.showingDesktop = true
            checkAlpha(0.68)
            motion.showingDesktop = false
            style.editMode = true
            checkAlpha(0.86)
            bg.cfg = {backgroundColor: {enabled: true, sourceType: 0, alpha: 0.81}}
            checkAlpha(0.81)
            bg.cfg = {backgroundColor: original}
            style.editMode = false
            checkAlpha(0.95)
            style.panelState = {visibleWindows: true}
            checkAlpha(0.86)
        }
    }
}
