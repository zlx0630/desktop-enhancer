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
                verify(findChild(popup.item.mainItem, "messages"))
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
