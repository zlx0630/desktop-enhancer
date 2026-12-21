import QtQuick
import QtTest
import "../../plasmoids/com.zlx.messageisland/contents/ui/core" as Core

TestCase {
    name: "Core"
    Core.IslandCore { id: rules }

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
    function test_read() {
        verify(rules.unread(false, new Date(101), new Date(100)))
        verify(!rules.unread(false, new Date(100), new Date(100)))
        verify(!rules.unread(true, new Date(101), new Date(100)))
    }
}
