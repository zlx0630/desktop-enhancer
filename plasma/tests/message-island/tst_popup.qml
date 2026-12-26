import QtQuick
import QtTest
import "../../plasmoids/com.zlx.messageisland/contents/ui" as UI

Item {
    id: panel
    width: 800
    height: 40
    Item { id: clock; width: 120; height: 40; x: 340 }
    UI.MessagePopup {
        id: popup
        adapter: QtObject {
            readonly property var panel: ({clockItem: clock})
            readonly property var globals: ({notificationSettings: {
                historyBlacklistedApplications: [],
                historyBlacklistedServices: [],
                lowPriorityHistory: false
            }})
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
    }
}
