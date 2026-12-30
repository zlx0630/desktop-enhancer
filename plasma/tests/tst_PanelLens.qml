pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel

Item {
    id: scene
    width: 580
    height: 120

    // 模拟两个有独立边距、圆角和编辑状态的横向面板。
    component Bar: Item {
        id: bar
        width: 510
        height: 40
        property bool editMode: false
        property var panelState: ({visibleWindows: true})
        property Item panelBgItem: background
        property alias motion: motion
        Rectangle {
            id: background
            x: 5
            y: 2
            width: 500
            height: 36
            radius: 18
            z: -1
            color: "#151515"
            property bool isPanel: true
            property bool cfgEnabled: true
            property var cfg: ({backgroundColor: {enabled: true, sourceType: 0, alpha: 0.86}})
            property var bgColorCfg: cfg.backgroundColor
        }
        Panel.PanelMotion {
            id: motion
            colorizer: bar
            taskList: null
            showingDesktop: false
        }
    }
    Bar {
        id: first
        MouseArea {
            id: button
            x: 40
            width: 48
            height: 40
            hoverEnabled: true
            HoverHandler { id: preview }
        }
    }
    Bar { id: second; x: 50; y: 70 }
    SignalSpy { id: clicks; target: button; signalName: "clicked" }
    SignalSpy { id: wheels; target: button; signalName: "wheel" }

    TestCase {
        name: "PanelLens"
        when: windowShown

        function test_lightAndEdges() {
            // 1. 取静态背景作对照，检查光斑局限在指针附近，近侧玻璃边缘更亮。
            mouseMove(scene, 20, 58)
            const lens = findChild(first.motion, "panelGlassLens")
            tryCompare(lens, "visible", false)
            const surface = first.panelBgItem
            // QtTest 返回物理像素。按本窗口缩放倍率取每个逻辑像素的中心。
            const pixel = value => Math.floor((value + 0.5) * scene.Window.window.devicePixelRatio)
            const top = pixel(surface.y)
            const bottom = pixel(surface.y + surface.height - 1)
            const plain = grabImage(scene)
            mouseMove(surface, 155, 4)
            tryCompare(lens, "opacity", 1)
            const upper = grabImage(scene)
            const upperX = pixel(surface.x + 155)
            verify(upper.red(upperX, top) > plain.red(upperX, top))
            verify(upper.red(upperX, pixel(surface.y + 4)) > plain.red(upperX, pixel(surface.y + 4)))
            verify(upper.red(upperX, top) > upper.red(upperX, bottom))
            compare(upper.pixel(pixel(25), pixel(20)), plain.pixel(pixel(25), pixel(20)))

            // 2. 移向下边缘时亮暗互换，贴近左端时不能画到圆角外。
            mouseMove(surface, 175, 32)
            tryCompare(lens, "focusPoint", Qt.point(175, 32))
            const lower = grabImage(scene)
            const lowerX = pixel(surface.x + 175)
            verify(lower.red(lowerX, bottom) > lower.red(lowerX, top))
            mouseMove(surface, 2, 18)
            tryCompare(lens, "focusPoint", Qt.point(2, 18))
            const cornerX = pixel(surface.x + 1)
            compare(grabImage(scene).pixel(cornerX, top), plain.pixel(cornerX, top))

            // 3. 进入面板边距后光斑原地消失。
            mouseMove(first, 2, 20)
            tryCompare(lens, "visible", false)
            compare(lens.focusPoint, Qt.point(2, 18))
            verify(grabImage(scene).equals(plain))
        }

        function test_inputAndScreens() {
            // 1. 前景按钮与悬停提示仍能收到移动、单击和滚轮事件。
            const left = findChild(first.motion, "panelGlassLens")
            const right = findChild(second.motion, "panelGlassLens")
            mouseMove(button, 24, 20)
            tryCompare(left, "opacity", 1)
            compare(left.focusPoint, Qt.point(59, 18))
            compare(button.containsMouse, true)
            compare(preview.hovered, true)
            mouseClick(button, 24, 20)
            mouseWheel(button, 24, 20, 0, 120)
            compare(clicks.count, 1)
            compare(wheels.count, 1)
            compare(right.visible, false)

            // 2. 光心按各面板的局部坐标定位，移走后互不残留。
            mouseMove(second, 490, 23)
            tryCompare(left, "visible", false)
            tryCompare(right, "opacity", 1)
            compare(right.focusPoint, Qt.point(485, 21))
            compare(preview.hovered, false)
            mouseMove(scene, 20, 58)
            tryCompare(right, "visible", false)
        }

        function test_suspendAndRestore() {
            // 1. 编辑、移除主题组件、关闭动效时即时退出，不改变原背景。
            const current = () => first.panelBgItem.children.find(c => c.objectName === "panelGlassLens")
            mouseMove(first, 280, 16)
            tryCompare(current(), "opacity", 1)
            first.editMode = true
            verify(!current())
            mouseMove(scene, 20, 58)
            first.editMode = false
            compare(current().visible, false)
            first.motion.colorizer = null
            mouseMove(first, 170, 13)
            verify(!current())
            first.motion.colorizer = first
            first.motion.enabled = false
            mouseMove(first, 250, 18)
            verify(!current())

            // 2. 恢复后跟随新位置，退出时释放光影。
            first.motion.enabled = true
            mouseMove(first, 360, 17)
            tryCompare(current(), "opacity", 1)
            compare(current().focusPoint, Qt.point(355, 15))
            mouseMove(scene, 20, 58)
            tryCompare(current(), "visible", false)
        }
    }
}
