import QtQuick
import QtTest
import "../../plasmoids/com.zlx.messageisland/contents/ui" as UI

Item {
    width: 900
    height: 200
    Item { id: clock; x: 500; width: 128; height: 40 }
    UI.Island { id: island; anchorItem: clock }
    UI.UnreadClock { id: unread; anchorItem: clock; preview: island; available: true }
    SignalSpy { id: requested; target: unread; signalName: "requestCenter" }
    SignalSpy { id: activated; target: island; signalName: "activate" }
    TestCase {
        name: "Island"
        when: windowShown
        function test_unread() {
            verify(unread.visible)
            mouseClick(unread,30,12)
            compare(requested.count,0)
            unread.unread = 2
            verify(unread.visible)
            mouseClick(unread,30,12)
            compare(requested.count,1)
            unread.available = false
            verify(!unread.visible)
            unread.available = true
            unread.unread = 0
            verify(unread.visible)
            mouseClick(unread,30,12,Qt.MiddleButton)
            compare(requested.count,2)
        }
        function test_scroll() {
            mouseMove(parent,20,10)
            island.present(3,"chat","Preview","Long message ".repeat(12),"system-file-manager",true)
            const body = findChild(island,"bodyText")
            wait(600)
            compare(body.x,0)
            verify(island.displayTime > 8000)
            wait(1300)
            verify(body.x < -8)
            mouseMove(island, 45, 12)
            tryCompare(island, "inspecting", true)
            const pausedX = body.x
            wait(350)
            compare(body.x, pausedX)
            mouseMove(parent,20,10)
            tryVerify(() => body.x < pausedX - 3)
            compare(island.width,432)
            island.present(4,"chat","Preview","Short","system-file-manager",true)
            wait(65)
            verify(island.swapProgress > 0 && island.swapProgress < 1)
            tryCompare(island, "swapProgress", 1)
            compare(body.x,0)
            compare(island.displayTime,8000)
            wait(1600)
            compare(body.x,0)
            island.dismiss()
            tryCompare(island,"visible",false)
        }
        function test_hover() {
            mouseMove(parent, 20, 10)
            island.present(1,"wechat","Preview","New message","wechat",true)
            wait(350)
            compare(island.x + island.width,642)
            island.present(2,"wechat","Preview","New message","wechat",true)
            compare(island.amount,2)
            island.present(2,"wechat","Preview","Updated message","wechat",true)
            compare(island.amount,2)
            mouseMove(island,40,15)
            tryCompare(island,"inspecting",true)
            wait(8200)
            verify(island.opened)
            mouseClick(island,40,15)
            compare(activated.count,1)
            mouseMove(parent, 10, 10)
            wait(4200)
            verify(island.opened)
            tryCompare(island,"opened",false,8600)
            tryCompare(island,"visible",false)
            compare(island.body,"")
        }
    }
}
