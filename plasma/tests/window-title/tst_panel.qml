import QtQuick
import QtTest
import "../../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as UI
import "../../plasmoids/org.desktopenhancer.windowtitle/contents/ui/core" as Core

Item {
    width: 500; height: 40
    Core.WindowTitle { id: model; screenRect: Qt.rect(0,0,0,0) }
    UI.TitleBar {
        id: bar
        anchors.fill: parent
        caption: "中文 - Window"
        iconSource: "folder"
        iconSize: 30; fontSize: 15
        allowClose: true; allowMaximize: true; allowWheel: true
    }
    SignalSpy { id: events; target: bar; signalName: "gesture" }
    TestCase {
        name: "Panel"
        when: windowShown
        function test_empty() {
            compare(model.available, false)
            compare(model.caption, "")
            model.trigger(Core.WindowTitle.Close)
            verify(bar.implicitWidth > 40)
        }
        function test_emptyIcon() {
            // 仅显示桌面活动名称时，图标和图文间隙一起收起。
            const withIcon = bar.implicitWidth
            bar.iconSource = ""
            tryCompare(bar, "implicitWidth", withIcon - bar.height - 4)
            bar.iconSource = "folder"
            tryCompare(bar, "implicitWidth", withIcon)
        }
        function test_gestures() {
            events.clear()
            mouseClick(bar, 30, 15, Qt.MiddleButton)
            compare(events.signalArguments[0][0], Core.WindowTitle.Close)
            bar.allowClose = false
            mouseClick(bar, 30, 15, Qt.MiddleButton)
            compare(events.count, 1)
            mouseDoubleClickSequence(bar, 30, 15, Qt.LeftButton)
            compare(events.signalArguments[1][0], Core.WindowTitle.Maximize)
            mouseWheel(bar, 30, 15, 0, 120)
            compare(events.signalArguments[2][0], Core.WindowTitle.Cycle)
        }

        function test_titleMotion() {
            const incoming = findChild(bar, "incomingTitle")
            const outgoing = findChild(bar, "outgoingTitle")
            tryCompare(incoming, "caption", "中文 - Window")
            compare(bar.progress, 1)

            // 1. 同一窗口的实时标题更新不触发过渡。
            bar.caption = "进度 32%"
            tryCompare(incoming, "caption", bar.caption)
            compare(bar.progress, 1)
            verify(!outgoing.visible)

            // 2. 序号先变化也应同时取得新标题和图标，淡出时保留原配对。
            bar.transitionDuration = 240
            bar.windowRevision++
            bar.iconSource = "edit-copy"
            bar.caption = "终端"
            tryVerify(() => bar.progress > 0 && bar.progress < 1)
            compare(outgoing.caption, "进度 32%")
            compare(outgoing.iconSource, "folder")
            compare(incoming.caption, "终端")
            compare(incoming.iconSource, "edit-copy")
            verify(outgoing.y < 0 && incoming.y > 0)
            fuzzyCompare(outgoing.opacity + incoming.opacity, 1, 0.001)

            // 3. 切换未结束时再次换窗，以最后一条通知为准，长标题仍按可用宽度截断。
            bar.caption = "文档".repeat(120)
            bar.windowRevision++
            bar.iconSource = "text-plain"
            tryCompare(incoming, "caption", bar.caption)
            tryCompare(outgoing, "caption", "")
            compare(bar.progress, 1)
            compare(incoming.iconSource, "text-plain")
            verify(bar.implicitWidth > bar.width)
            compare(incoming.width, bar.width)
            compare(outgoing.iconSource, "")
            verify(!outgoing.visible)

            // 4. 中途关闭组件时停在最新标题，重新显示时不重播。
            bar.windowRevision++
            bar.caption = "另一个窗口"
            tryVerify(() => outgoing.visible)
            bar.enabled = false
            compare(bar.progress, 1)
            compare(outgoing.caption, "")
            bar.caption = "中文 - Window"
            bar.iconSource = "folder"
            bar.windowRevision++
            tryCompare(incoming, "caption", bar.caption)
            compare(bar.progress, 1)
            bar.enabled = true

            // 5. 关闭系统动效时跳过过渡。
            bar.transitionDuration = 0
            bar.windowRevision++
            bar.caption = "无动画"
            tryCompare(incoming, "caption", "无动画")
            compare(bar.progress, 1)
            verify(!outgoing.visible)
        }
    }
}
