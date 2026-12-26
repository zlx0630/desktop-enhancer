import QtQuick
import QtTest
import org.kde.kirigami as Kirigami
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
        function test_compact() {
            // 1. 短通知只占需要的宽度，右侧始终对齐时钟。
            mouseMove(parent,20,10)
            island.present(6,"chat","消息","收到","notifications",true)
            tryCompare(island,"progress",1)
            const body = findChild(island, "bodyText")
            compare(body.font.family, "MiSans")
            compare(body.font.weight, Font.Medium)
            compare(body.font.styleName, "Medium")
            compare(body.renderType, Text.NativeRendering)
            verify(island.width >= island.clockWidth && island.width < 300)
            compare(island.x + island.width,642)
            compare(island.overflow,0)

            // 2. 原位更新时按最终宽度决定是否截断，避免过渡期间误延长计时。
            const compact = island.width
            island.present(6,"chat","消息","下午三点开会，请准时参加","notifications",true)
            compare(island.overflow,0)
            tryVerify(() => island.width > compact)
            compare(island.x + island.width,642)
            island.dismiss()
            tryCompare(island,"visible",false)
        }
        function test_summary() {
            // 1. 静态摘要在旧版跑马灯启动时间之后仍保持首行不动。
            mouseMove(parent,20,10)
            const text = "会议改到下午三点，请查收 Agenda 👋 ".repeat(100)
            island.present(3,"chat","Preview",text,"system-file-manager",true)
            const body = findChild(island,"bodyText")
            tryCompare(island,"progress",1)
            compare(island.width,432)
            verify(island.displayTime > 8000 && island.displayTime <= 20000)
            verify(body.truncated)
            compare(body.lineCount,1)
            wait(1500)
            compare(body.x,0)

            // 2. 超长通知在全文窗口可手动读到末尾，下条消息重新从顶部显示。
            mouseMove(island, 45, 12)
            tryCompare(island, "inspecting", true)
            const view = findChild(island,"previewTip").mainItem
            const detail = findChild(view,"messageDetail")
            compare(detail.text, "Preview\n" + text)
            verify(!detail.truncated)
            verify(view.contentHeight > view.implicitHeight)
            view.contentY = view.contentHeight - view.height
            verify(view.contentY > 0)
            mouseMove(parent,20,10)
            island.present(4,"chat","Preview","Short","system-file-manager",true)
            compare(view.contentY,0)
            if (Kirigami.Units.shortDuration > 0) {
                verify(body.opacity < 1)
                tryCompare(body,"opacity",1)
            } else {
                compare(body.opacity,1)
            }
            tryVerify(() => island.width < island.limit)
            compare(island.overflow,0)
            verify(!body.truncated)
            compare(body.x,0)
            compare(island.displayTime,8000)
            mouseClick(island,45,12,Qt.RightButton)
            tryCompare(island,"visible",false)
            compare(body.text,"")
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
