import QtQuick
import QtTest
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel

Rectangle {
    width: 640
    height: 40
    color: "#202024"
    Item {
        anchors.fill: parent
        Item {
            id: clock
            x: 300
            y: 6
            width: 114
            height: 28
            Text { anchors.centerIn: parent; color: "white"; text: "周六 11:06:45" }
            MouseArea {
                id: calendar
                anchors.fill: parent
                property int clicks: 0
                onClicked: ++clicks
            }
        }
    }
    Item {
        objectName: "messageIslandClock"
        property QtObject preview: QtObject {
            id: message
            property bool opened: false
            property real progress: 0
        }
    }
    Panel.ClockMeter { id: meter; anchorItem: clock; margin: 14 }
    QtObject {
        id: popup
        property bool visible: true
        property bool showingProgress: true
        property string icon: "audio-volume-medium"
        property var osdValue: 46
        property int osdMaxValue: 100
        property string osdAdditionalText: ""
    }

    TestCase {
        name: "ClockMeter"
        when: windowShown

        function test_adjustmentsAndTimeout() {
            tryCompare(meter, "available", true)
            meter.present(popup)
            compare(popup.visible, false)
            tryCompare(meter, "progress", 1)
            compare(meter.x + meter.width, clock.x + clock.width + meter.margin)
            compare(meter.percent, 46)
            mouseClick(clock)
            compare(calendar.clicks, 1)

            popup.icon = "audio-volume-high-warning"
            popup.osdMaxValue = 150
            popup.osdValue = 125
            meter.present(popup)
            compare(meter.percent, 125)
            compare(meter.maximum, 150)
            popup.icon = "audio-volume-muted"
            popup.showingProgress = false
            popup.osdValue = "静音"
            meter.present(popup)
            compare(meter.percent, 0)
            popup.icon = "video-display-brightness"
            popup.osdMaxValue = 100
            popup.showingProgress = true
            popup.osdValue = 80
            popup.osdAdditionalText = "内置屏幕"
            meter.present(popup)
            compare(meter.percent, 80)
            compare(meter.displayName, "内置屏幕")
            tryCompare(meter, "visible", false, 2500)
            compare(clock.x, 300)
            compare(clock.opacity, 1)
        }

        function test_nativeFallbackAndNotification() {
            popup.osdAdditionalText = ""
            popup.showingProgress = true
            popup.icon = "video-display-brightness"
            popup.osdValue = 30
            meter.present(popup)
            tryCompare(meter, "visible", true)
            message.opened = true
            compare(meter.visible, false)
            message.progress = 0.5
            message.opened = false
            popup.visible = true
            meter.present(popup)
            verify(popup.visible)
            message.progress = 0
            verify(!meter.visible)

            popup.showingProgress = false
            popup.osdValue = "A: 35%\nB: 60%"
            meter.present(popup)
            verify(popup.visible)
            popup.showingProgress = true
            popup.osdValue = 38
            popup.icon = "input-touchpad-off"
            meter.present(popup)
            verify(popup.visible)
            popup.icon = "audio-volume-high"
            popup.osdAdditionalText = "播放器"
            meter.present(popup)
            verify(popup.visible)
        }

        function test_micAndKeyboardOsd() {
            tryCompare(meter, "available", true)
            popup.osdAdditionalText = ""
            popup.visible = true
            popup.showingProgress = false
            popup.icon = "microphone-sensitivity-muted"
            popup.osdValue = "已静音"
            meter.present(popup)
            compare(popup.visible, false)
            tryCompare(meter, "visible", true)
            compare(meter.percent, 0)

            popup.visible = true
            popup.showingProgress = true
            popup.osdMaxValue = 100
            popup.osdValue = 65
            popup.icon = "microphone-sensitivity-medium"
            meter.present(popup)
            compare(popup.visible, false)
            compare(meter.percent, 65)

            popup.visible = true
            popup.icon = "input-keyboard-brightness"
            popup.osdValue = 40
            meter.present(popup)
            compare(popup.visible, false)
            compare(meter.percent, 40)
        }

        function test_powerWave() {
            tryCompare(meter, "available", true)
            verify(!meter.visible)
            compare(meter.powerWaveColor("power-saver"), Qt.color("#7ef2c8"))
            compare(meter.powerWaveColor("performance"), Qt.color("#ffb067"))
            meter.flashPowerWave("power-saver")
            compare(meter.powerProfileWave, "power-saver")
            verify(!meter.visible)
            meter.flashPowerWave("balanced")
            compare(meter.powerProfileWave, "balanced")
            verify(!meter.visible)
            meter.flashPowerWave("performance")
            compare(meter.powerProfileWave, "performance")
            verify(!meter.visible)
        }
    }
}
