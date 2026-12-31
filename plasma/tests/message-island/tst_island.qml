import QtQuick
import QtTest
import org.kde.kirigami as Kirigami
import "../../plasmoids/org.desktopenhancer.messageisland/contents/ui" as UI
import "../../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel

Item {
    width: 900
    height: 200
    // 和顶栏一致，时钟位于网格中，消息与调节提示挂在网格外。
    Item {
        width: parent.width
        height: 40
        Item { id: clock; x: 500; width: 128; height: 40 }
    }
    UI.Island { id: island; anchorItem: clock }
    UI.UnreadClock { id: unread; objectName: "messageIslandClock"; anchorItem: clock; preview: island; available: true }
    Panel.ClockMeter { id: meter; anchorItem: clock; margin: 14 }
    QtObject {
        id: osd
        property bool visible: true
        property bool showingProgress: true
        property string icon: "audio-volume-medium"
        property int osdValue: 45
        property int osdMaxValue: 100
        property string osdAdditionalText: ""
    }
    SignalSpy { id: requested; target: unread; signalName: "requestCenter" }
    SignalSpy { id: activated; target: island; signalName: "activate" }
    TestCase {
        name: "Island"
        when: windowShown
        function test_unread() {
            const tip = findChild(unread, "unreadTip")
            verify(tip)
            verify(unread.visible)
            compare(tip.active, false)
            mouseClick(unread,30,12)
            compare(requested.count,0)
            unread.unread = 2
            verify(unread.visible)
            compare(tip.active, true)
            mouseClick(unread,30,12)
            compare(requested.count,1)
            unread.available = false
            verify(!unread.visible)
            compare(tip.active, false)
            unread.available = true
            unread.unread = 0
            verify(unread.visible)
            compare(tip.active, false)
            mouseClick(unread,30,12,Qt.MiddleButton)
            compare(requested.count,2)
        }
        function test_compact() {
            // 1. 短通知只占需要的宽度，右侧始终对齐时钟。
            mouseMove(parent,20,10)
            island.present(6,"chat","消息","收到","notifications",true)
            tryCompare(island,"progress",1)
            const body = findChild(island, "bodyText")
            compare(body.font.family, Qt.application.font.family)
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
        function test_reversePreview() {
            // 1. 展开还没结束时收起，再到达一条新通知，时钟右端始终不动。
            mouseMove(parent, 20, 10)
            island.present(41, "chat", "消息", "上一个预览", "notifications", true)
            if (Kirigami.Units.shortDuration > 0) {
                tryVerify(() => island.progress > 0 && island.progress < 1)
            } else {
                compare(island.progress, 1)
            }
            island.dismiss()
            island.present(42, "chat", "消息", "新的预览", "notifications", true)
            tryCompare(island, "progress", 1)
            compare(island.x + island.width, 642)
            compare(island.messageId, 42)
            compare(island.body, "新的预览")
            // 2. 过渡速度不改变阅读时限，关闭后仍清除正文。
            compare(island.displayTime, 8000)
            island.dismiss()
            tryCompare(island, "visible", false)
            compare(island.body, "")
        }
        function test_summary() {
            // 1. 超长正文展开后先停一秒，再单独移动正文，允许超过二十秒读完。
            mouseMove(parent,20,10)
            const text = "会议改到下午三点，请查收 Agenda 👋 ".repeat(100)
            island.present(3,"chat","Preview",text,"system-file-manager",true)
            const body = findChild(island,"bodyText")
            tryCompare(island,"progress",1)
            compare(island.width,432)
            compare(body.lineCount,1)
            const left = body.parent.x
            const right = left + body.parent.width
            wait(600)
            compare(body.x,0)
            if (Kirigami.Units.shortDuration > 0) {
                verify(island.displayTime > 20000)
                verify(!body.truncated)
                tryVerify(() => body.x < -12, 1800)
                compare(body.parent.x, left)
                compare(body.parent.x + body.parent.width, right)
            } else {
                compare(island.displayTime, 20000)
                verify(body.truncated)
            }

            // 2. 悬停时保留阅读位置，全文窗口仍可手动读到末尾。
            mouseMove(island, 45, 12)
            tryCompare(island, "inspecting", true)
            const paused = body.x
            wait(200)
            compare(body.x,paused)
            const view = findChild(island,"previewTip").mainItem
            const detail = findChild(view,"messageDetail")
            compare(detail.text, "Preview\n" + text)
            verify(!detail.truncated)
            verify(view.contentHeight > view.implicitHeight)
            view.contentY = view.contentHeight - view.height
            verify(view.contentY > 0)
            mouseMove(parent,20,10)
            if (Kirigami.Units.shortDuration > 0) {
                tryVerify(() => body.x < paused - 5)
                island.present(3,"chat","Preview",text,"system-file-manager",true)
                verify(body.x < paused)
                // 3. 悬停时收到新的长消息，保持在新消息开头，移开后才起步。
                mouseMove(island,45,12)
                tryCompare(island,"inspecting",true)
                island.present(8,"chat","Preview","更新 " + text,"system-file-manager",true)
                wait(1300)
                compare(body.x,0)
                compare(view.contentY,0)
                mouseMove(parent,20,10)
                tryVerify(() => body.x < -5)
            }
            // 4. 新正文从头开始（含垂直轻推落位），短消息不再移动，进度微光丝正常可见。
            island.present(4,"chat","Preview","Short","system-file-manager",true)
            compare(view.contentY,0)
            const filament = findChild(island, "readingProgress")
            verify(!!filament && filament.visible)
            if (Kirigami.Units.shortDuration > 0) {
                verify(body.opacity < 1)
                tryCompare(body,"opacity",1)
                tryCompare(body,"slideY",0)
            } else {
                compare(body.opacity,1)
                compare(body.slideY,0)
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
        function test_inlineAdjustment() {
            // 1. 让一条长通知开始滚动，记录正文的实际位置和两侧边界。
            mouseMove(parent, 20, 10)
            island.present(19, "chat", "通知", "明天上午九点开会，请提前准备。".repeat(4), "notifications", true)
            tryCompare(island, "progress", 1)
            const body = findChild(island, "bodyText")
            const left = body.parent.x
            const width = body.parent.width
            const offset = island.overflow
            if (island.scrollable) tryVerify(() => body.x < -5, 2000)
            const before = body.x

            // 2. 音量和亮度共用时间一栏，切换时不挤压正文，也不回到开头。
            compare(meter.status, unread)
            meter.present(osd)
            compare(osd.visible, false)
            tryCompare(meter, "progress", 1)
            const percent = findChild(island, "meterPercent")
            verify(percent && percent.visible)
            compare(percent.text, "45%")
            compare(island.meterSlot.meterProgress, 1)
            compare(body.parent.x, left)
            compare(body.parent.width, width)
            compare(island.overflow, offset)
            if (island.scrollable) tryVerify(() => body.x < before - 6)
            osd.visible = true
            osd.icon = "audio-volume-high-warning"
            osd.osdMaxValue = 150
            osd.osdValue = 150
            meter.present(osd)
            compare(percent.text, "150%")
            verify(percent.width <= island.meterSlot.width - 18)
            osd.visible = true
            osd.icon = "video-display-brightness"
            osd.osdMaxValue = 100
            osd.osdValue = 72
            meter.present(osd)
            compare(osd.visible, false)
            compare(percent.text, "72%")
            tryCompare(island.meterSlot, "meterProgress", 0, 2500)
            verify(island.opened)
            compare(body.parent.width, width)

            // 3. 消息收起不补播之前的提示，窄屏没有时间栏时由系统显示。
            meter.present(osd)
            tryCompare(meter, "visible", true)
            island.dismiss()
            tryCompare(island, "visible", false)
            verify(!meter.visible)
            const savedX = clock.x
            try {
                clock.x = 36
                island.present(20, "chat", "通知", "窄屏", "notifications", true)
                tryCompare(island, "progress", 1)
                verify(island.compact)
                osd.visible = true
                meter.present(osd)
                verify(osd.visible)
                verify(!meter.visible)
            } finally {
                island.dismiss()
                clock.x = savedX
                tryCompare(island, "visible", false)
            }
        }
        function test_readOnce() {
            if (Kirigami.Units.shortDuration === 0) return
            // 1. 读到末字时与可见区右侧齐平，收尾停顿期间不回卷。
            mouseMove(parent,20,10)
            island.present(7,"chat","通知","本周五下午三点开会，请带上电脑和会议资料。","notifications",true)
            const body = findChild(island, "bodyText")
            tryCompare(island, "progress", 1)
            verify(island.overflow > 0)
            const end = -island.overflow
            tryCompare(body, "x", end, island.travelMs + 2400)
            verify(Math.abs(body.x + body.implicitWidth - body.parent.width) < 1)
            wait(600)
            compare(body.x, end)
            verify(island.opened)
            // 2. 只播放一次，收起后清空正文和位移。
            tryCompare(island, "visible", false, 8000)
            compare(body.x, 0)
            compare(body.text, "")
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
