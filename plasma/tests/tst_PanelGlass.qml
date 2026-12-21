import QtQuick
import QtQuick.Layouts
import QtTest
import "../plasmoids/com.zlx.windowtitle/contents/ui" as Panel
import "../plasmoids/com.zlx.windowtitle/contents/ui/core" as Core

Item {
    id: screen
    width: 800
    height: 56
    property var panelMask: "stock"
    property point floatingTranslucentItemOffset: Qt.point(8, 8)
    property real topShadowMargin: 5
    property real bottomShadowMargin: 6
    Item {
        id: frame
        property string imagePath: "widgets/panel-background"
        opacity: 0.7
    }
    Item {
        id: host
        anchors.fill: parent
        Item {
            anchors.fill: parent
            GridLayout {
                id: row
                anchors.fill: parent
                columnSpacing: 7
                Item {
                    id: clock
                    property var applet: ({plasmoid: {pluginName: "org.kde.plasma.digitalclock"}})
                    Layout.topMargin: 9
                    Text { id: timeText; text: "15:15"; color: "red" }
                }
            }
        }
    }
    Core.WindowTitle { id: model; glassEnabled: true }
    Panel.PanelGlass {
        id: glass
        grid: row
        panel: screen
        title: model
        inset: 2
        alpha: 0.86
    }
    TestCase {
        name: "PanelGlass"
        when: windowShown

        function test_geometryAndRestore() {
            tryCompare(glass, "ready", true)
            compare(frame.opacity, 0)
            compare(row.columnSpacing, 0)
            compare(host.anchors.leftMargin, -2)
            compare(host.anchors.topMargin, 2)
            compare(clock.Layout.topMargin, 4)
            compare(clock.Layout.leftMargin, 14)
            compare(timeText.color, "#ffffff")
            verify(screen.panelMask !== "stock")
            glass.inset = 1
            compare(clock.Layout.topMargin, 3)
            compare(clock.Layout.leftMargin, 12)
            glass.enabled = false
            tryCompare(frame, "opacity", 0.7)
            compare(timeText.color, "#ff0000")
            compare(row.columnSpacing, 7)
            compare(host.anchors.leftMargin, 0)
            compare(clock.Layout.topMargin, 9)
            compare(screen.panelMask, "stock")
            compare(screen.topShadowMargin, 5)
            compare(screen.bottomShadowMargin, 6)
            glass.enabled = true
            tryCompare(frame, "opacity", 0)
        }
    }
}
