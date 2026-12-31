import QtQuick
import QtTest
import "../../plasmoids/org.desktopenhancer.messageisland/contents/ui" as UI

Item {
    id: panel
    width: 800
    height: 40
    Item { id: clock; width: 120; height: 40; x: 340 }
    UI.MessagePopup {
        id: popup
        adapter: QtObject {
            property int dndToggles: 0
            function toggleDoNotDisturb() { ++dndToggles }
            readonly property var panel: ({clockItem: clock})
            readonly property var globals: ({
                inhibited: false,
                notificationSettings: {
                    historyBlacklistedApplications: [],
                    historyBlacklistedServices: [],
                    lowPriorityHistory: false
                }
            })
        }
    }
    TestCase {
        name: "MessagePopup"
        when: windowShown
        function test_lifetime() {
            const history = popup.history
            verify(!popup.item)
            verify(!history.markRead("unknown-test-id"))
            for (let i = 0; i < 3; ++i) {
                popup.toggle()
                tryCompare(popup, "opened", true)
                // 重开后只由最外层申请模糊，内层按钮沿用同一块无描边玻璃。
                const list = findChild(popup.item.mainItem, "messages")
                const action = findChild(popup.item.mainItem, "markAll")
                verify(list && action)
                compare(list.parent.blurWindow, true)
                compare(list.parent.outlined, false)
                compare(action.parent.blurWindow, false)
                compare(action.parent.outlined, false)
                compare(history.window, popup.item)
                popup.toggle()
                tryCompare(popup, "item", null)
                compare(popup.history, history)
                compare(history.window, null)
            }
        }
        function test_readAndReopen() {
            // 1. 全部已读后，退场结束应关闭并释放弹窗，包括系统禁用动画的场景。
            popup.toggle()
            tryCompare(popup, "opened", true)
            const action = findChild(popup.item.mainItem, "markAll")
            verify(!!action)
            action.clicked(null)
            tryCompare(popup, "item", null)
            // 2. 再次打开应从正常状态开始，不能继承上次的退场进度。
            popup.toggle()
            tryCompare(popup, "opened", true)
            const center = findChild(popup.item.mainItem, "messages").parent
            compare(center.exitProgress, 0)
            tryCompare(center, "reveal", 1)
            popup.toggle()
            tryCompare(popup, "item", null)
        }
        function test_reopen() {
            popup.toggle()
            tryCompare(popup, "opened", true)
            popup.item.visible = false
            popup.toggle()
            wait(250)
            verify(popup.opened)
            popup.item.visible = false
            tryCompare(popup, "item", null)
        }
        function test_accentContrast() {
            popup.toggle()
            tryCompare(popup, "opened", true)
            const center = findChild(popup.item.mainItem, "messages").parent
            compare(center.contrastInk("#d8f2e8"), Qt.color("#060606"))
            compare(center.contrastInk("#1c324f"), Qt.color("white"))
            popup.toggle()
            tryCompare(popup, "item", null)
        }
        function test_focusToggle() {
            popup.toggle()
            tryCompare(popup, "opened", true)
            const toggle = findChild(popup.item.mainItem, "focusToggle")
            verify(!!toggle)
            compare(toggle.parent.blurWindow, false)
            compare(toggle.parent.outlined, false)
            const before = popup.adapter.dndToggles
            toggle.clicked(null)
            compare(popup.adapter.dndToggles, before + 1)
            popup.toggle()
            tryCompare(popup, "item", null)
        }
    }
}
