import QtQuick
import QtQuick.Window as W
import org.kde.kwin

W.Window {
    id: osd
    flags: Qt.FramelessWindowHint | Qt.X11BypassWindowManagerHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    visible: reveal > 0.01

    color: "transparent"
    width: dots.width + 34
    height: 32

    // 每次切换桌面时更新索引，避免取到另一块屏幕的当前桌面。
    property int selectedIndex: 0
    property real reveal: 0
    Behavior on reveal {
        NumberAnimation { duration: 140; easing.type: Easing.OutQuint }
    }

    /**
     * 在发生切换的屏幕下方显示指示器，连续切换时延长展示时间。
     */
    function indicate(current, screen) {
        // 1. 总览已展示桌面位置，无需重复提示。
        if (!screen || Workspace.isEffectActive("overview")) return
        const area = Workspace.clientArea(KWin.MaximizeArea, screen, current)
        const nextIndex = Workspace.desktops.indexOf(current)
        if (nextIndex >= 0) selectedIndex = nextIndex
        // 2. 按目标工作区定位，提示不占用鼠标和键盘焦点。
        x = Math.round(area.x + (area.width - width) / 2)
        y = area.y + area.height - height - 48
        reveal = 1
        hideTimer.restart()
    }

    Connections {
        target: Workspace
        function onCurrentDesktopChanged(previous, current, screen) {
            osd.indicate(current, screen)
        }
    }
    Timer {
        id: hideTimer
        interval: 600
        onTriggered: osd.reveal = 0
    }
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: "#e51b1b1b"
        border.color: "#45ffffff"
        opacity: osd.reveal
        scale: 0.92 + 0.08 * osd.reveal
        Item {
            id: dots
            anchors.centerIn: parent
            width: Math.max(0, Workspace.desktops.length * 17 - 9)
            height: 8
            Row {
                anchors.fill: parent
                spacing: 9
                Repeater {
                    model: Workspace.desktops.length
                    Rectangle {
                        width: 8
                        height: 8
                        radius: 4
                        color: "#58ffffff"
                    }
                }
            }
            // 活动桌面液态白滴：前缘快、后缘缓追，切桌面时自动拉伸滑渡。
            Rectangle {
                id: droplet
                readonly property real targetX: osd.selectedIndex * 17
                property real leadingX: targetX
                property real trailingX: targetX
                Behavior on leadingX { NumberAnimation { duration: 115; easing.type: Easing.OutQuint } }
                Behavior on trailingX { NumberAnimation { duration: 185; easing.type: Easing.OutCubic } }
                x: Math.min(leadingX, trailingX)
                width: 8 + Math.abs(leadingX - trailingX)
                height: 8
                radius: 4
                color: "#ffffff"
            }
        }
    }
}
