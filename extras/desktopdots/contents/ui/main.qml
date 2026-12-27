import QtQuick
import QtQuick.Window as W
import org.kde.kwin

W.Window {
    id: osd
    flags: Qt.FramelessWindowHint | Qt.X11BypassWindowManagerHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    visible: false

    color: "transparent"
    width: dots.width + 34
    height: 32

    // 每次切换桌面时更新索引，避免取到另一块屏幕的当前桌面。
    property int selectedIndex: 0

    /**
     * 在发生切换的屏幕下方显示指示器，连续切换时延长展示时间。
     */
    function indicate(current, screen) {
        // 1. 总览已展示桌面位置，无需重复提示。
        if (!screen || Workspace.isEffectActive("overview")) return
        const area = Workspace.clientArea(KWin.MaximizeArea, screen, current)
        selectedIndex = Workspace.desktops.indexOf(current)
        // 2. 按目标工作区定位，提示不占用鼠标和键盘焦点。
        x = Math.round(area.x + (area.width - width) / 2)
        y = area.y + area.height - height - 48
        visible = true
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
        onTriggered: osd.visible = false
    }
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: "#e51b1b1b"
        border.color: "#45ffffff"
        Row {
            id: dots
            anchors.centerIn: parent
            spacing: 9
            Repeater {
                model: Workspace.desktops.length
                Rectangle {
                    required property int index
                    width: 8
                    height: 8
                    radius: 4
                    scale: index === osd.selectedIndex ? 1.12 : 0.8
                    color: index === osd.selectedIndex ? "#ffffff" : "#8c8c8c"
                    Behavior on scale { NumberAnimation { duration: 100 } }
                    Behavior on color { ColorAnimation { duration: 100 } }
                }
            }
        }
    }
}
