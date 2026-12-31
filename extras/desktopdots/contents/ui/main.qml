import QtQuick
import QtQuick.Window as W
import org.kde.kwin

W.Window {
    id: osd
    flags: Qt.FramelessWindowHint | Qt.X11BypassWindowManagerHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    visible: reveal > 0.01

    color: "transparent"
    width: Math.max(dots.width + 78, 128)
    height: 34

    // 每次切换桌面时更新索引与占用状态，零轮询。
    property int selectedIndex: 0
    property var occupied: []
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
        const desktops = Workspace.desktops
        const count = desktops.length
        const prevIndex = selectedIndex
        const nextIndex = desktops.indexOf(current)
        if (nextIndex >= 0) selectedIndex = nextIndex
        if (count > 1 && nextIndex >= 0 && nextIndex !== prevIndex && (nextIndex === 0 || nextIndex === count - 1)) {
            boundaryBump.stop()
            droplet.edgeBounce = 0
            bumpOut.to = nextIndex === 0 ? -2.5 : 2.5
            boundaryBump.restart()
        }

        // 2. 仅在切桌面事件发生时扫描一次窗口占用状态。
        const busy = new Array(count).fill(false)
        const windows = Workspace.stackingOrder
        if (windows) {
            for (let i = 0; i < windows.length; ++i) {
                const w = windows[i]
                if (!w || w.desktopWindow || w.dock || w.skipPager || w.skipTaskbar || w.popupWindow) continue
                if (w.onAllDesktops) {
                    busy.fill(true)
                    break
                }
                const list = w.desktops
                if (!list) continue
                for (let j = 0; j < list.length; ++j) {
                    const idx = desktops.indexOf(list[j])
                    if (idx >= 0) busy[idx] = true
                }
            }
        }
        occupied = busy

        // 3. 按目标工作区定位，提示不占用鼠标和键盘焦点。
        const area = Workspace.clientArea(KWin.MaximizeArea, screen, current)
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
        interval: 650
        onTriggered: osd.reveal = 0
    }
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        gradient: Gradient {
            GradientStop { position: 0; color: "#e619222d" }
            GradientStop { position: 1; color: "#d811161e" }
        }
        border.width: 1
        border.color: "#40ffffff"
        opacity: osd.reveal
        scale: 0.92 + 0.08 * osd.reveal
        Row {
            anchors.centerIn: parent
            spacing: 12
            Item {
                id: dots
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, Workspace.desktops.length * 17 - 9)
                height: 12
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 9
                    Repeater {
                        model: Workspace.desktops.length
                        Rectangle {
                            required property int index
                            readonly property bool hasWindow: !!(osd.occupied && osd.occupied[index])
                            width: 8
                            height: 8
                            radius: 4
                            // 有窗口的桌面显示实心亮圆点，空桌面显示细腻空心环。
                            color: hasWindow ? "#9effffff" : "#1effffff"
                            border.width: hasWindow ? 0 : 1
                            border.color: "#52ffffff"
                        }
                    }
                }
                // 活动桌面液态白滴：前缘快、后缘缓追，切到首/末桌面时轻过冲回弹。
                Item {
                    id: droplet
                    readonly property real targetX: osd.selectedIndex * 17
                    property real leadingX: targetX
                    property real trailingX: targetX
                    property real edgeBounce: 0
                    Behavior on leadingX { NumberAnimation { duration: 115; easing.type: Easing.OutQuint } }
                    Behavior on trailingX { NumberAnimation { duration: 185; easing.type: Easing.OutCubic } }
                    SequentialAnimation {
                        id: boundaryBump
                        PauseAnimation { duration: 85 }
                        NumberAnimation { id: bumpOut; target: droplet; property: "edgeBounce"; to: 0; duration: 60; easing.type: Easing.OutQuad }
                        NumberAnimation { target: droplet; property: "edgeBounce"; to: 0; duration: 140; easing.type: Easing.OutBack; easing.overshoot: 1.8 }
                    }
                    x: Math.min(leadingX, trailingX) + edgeBounce
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8 + Math.abs(leadingX - trailingX)
                    height: 8
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width + 4
                        height: 12
                        radius: 6
                        color: "#ffffff"
                        opacity: 0.26
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: 4
                        color: "#ffffff"
                    }
                }
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 12
                color: "#28ffffff"
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: (osd.selectedIndex + 1) + "/" + Math.max(1, Workspace.desktops.length)
                color: "#d2dfef"
                font.pixelSize: 11
                font.weight: Font.Medium
                font.features: ({ "tnum": 1 })
            }
        }
    }
}
