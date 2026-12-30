import QtQuick
import QtTest
import "../plasmoids/org.desktopenhancer.messageisland/contents/ui/core" as Notification
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui/core" as Title

TestCase {
    name: "SharedTasks"
    Notification.IslandCore { id: island }
    Title.WindowTitle { id: first; screenRect: Qt.rect(0, 0, 1280, 800) }
    Title.WindowTitle { id: second; screenRect: Qt.rect(1280, 0, 1920, 1080) }

    function test_sourceAndScreens() {
        verify(island.taskSource !== null)
        verify(first.taskSource === second.taskSource)
        verify(first.taskSource === island.taskSource)
        compare(first.enabled, second.enabled)
        const initial = first.screenRect
        second.screenRect = Qt.rect(1280, 0, 2560, 1440)
        compare(first.screenRect, initial)
        verify(first.taskSource === second.taskSource)
        compare(island.windowRow(island.taskSource, "", ""), -1)
    }
}
