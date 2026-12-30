import QtQuick
import QtTest
import "../../plasmoids/org.desktopenhancer.messageisland/contents/ui/core" as Core

TestCase {
    name: "Core"
    Core.IslandCore { id: rules }
    ListModel { id: tray }

    function test_text() {
        compare(rules.plain("<b>项目</b>  &amp;  会议 🗓"), "项目 & 会议 🗓")
        compare(rules.plain("a\u0000b"), "a\u0000b")
    }
    function test_rules() {
        const normal = {message:true, critical:false, interactive:false, persistent:false, inhibited:false, hasText:true}
        verify(rules.eligible(normal))
        normal.interactive = true
        verify(!rules.eligible(normal))
        compare(rules.nextCount(3, "app", "app", true), 3)
        compare(rules.windowRow(null,"",""), -1)
    }
    function test_missingWindowIcon() {
        // 同一轮内重复未命中时，仍让每条通知自行回退，点击也不能指向其他窗口。
        const entry = "org.desktopenhancer.test.missing"
        verify(!rules.windowIcon(entry, "Missing"))
        verify(!rules.windowIcon(entry, "Missing"))
        compare(rules.windowRow(rules.taskSource, entry, "Missing"), -1)
    }
    function test_read() {
        verify(rules.unread(false, new Date(101), new Date(100)))
        verify(!rules.unread(false, new Date(100), new Date(100)))
        verify(!rules.unread(true, new Date(101), new Date(100)))
    }
    function test_trayService() {
        tray.clear()
        compare(rules.trayService(null, "wechat", ""), "")
        compare(rules.trayService(tray, "wechat", ""), "")
        tray.append({itemType: "Plasmoid", itemId: "wechat", ItemIsMenu: false, DataEngineSource: "widget"})
        tray.append({itemType: "StatusNotifier", itemId: "wechat", ItemIsMenu: true, DataEngineSource: "menu"})
        compare(rules.trayService(tray, "wechat", ""), "")
        tray.append({itemType: "StatusNotifier", itemId: "wechat", ItemIsMenu: false, DataEngineSource: "app"})
        compare(rules.trayService(tray, "wechat-universal.desktop", "微信"), "app")
        tray.append({itemType: "StatusNotifier", itemId: "wechat", ItemIsMenu: false, DataEngineSource: "other"})
        compare(rules.trayService(tray, "wechat", "微信"), "")
        tray.remove(2)
        compare(rules.trayService(tray, "wechat", "微信"), "other")
    }
}
