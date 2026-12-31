import QtQuick
import QtTest
import "../qt" as Settings

Item {
    QtObject {
        id: fake
        signal completed(var values, string error)
        property bool fail: false
        property int previews: 0
        function previewOptics() { previews += 1 }
        function request(changes) {
            const values={radius:12,inactive:12,blur:true,magiclamp:true,optics:true,tilecorners:true,appflow:true,tileglide:true,desktopdots:true,pinshot_watch:true,
                system:{power_profile:"power-saver",legion_service:"active"},options:{
                gap:6, previous_gap:6, tiling:true, follow_pointer:true, fit_margins:true, raise_on_move:true,
                show_title:true, message_island:true, draginset:true, screenpass:true, softfocusrise:true,
                wallfocus:true, battery_saver:true, fullscreen_saver:true, split_pill:true, task_progress:true, edge_glow:true
            }}
            completed(changes.next || values, fail ? "Write failed" : "")
        }
    }
    Settings.Main { id: win; backend: fake }
    TestCase {
        name: "DesktopSettings"
        when: windowShown
        function test_edit() {
            tryVerify(()=> !!win.saved)
            compare(win.draft.options.gap,6)
            verify(!win.dirty)
            win.edit("gap",8)
            compare(win.saved.options.gap,6)
            win.edit("radius",16)
            for (let page=0; page<4; page++){
                win.page=page
                wait(30)
                const key=win.pages[page].rows[0][0]
                const button=findChild(win.contentItem,key)
                verify(button)
                verify(button.checked)
                mouseClick(button)
                verify(!button.checked)
            }
            for (const [page, key] of [[0, "tilecorners"], [0, "split_pill"], [0, "desktopdots"], [1, "task_progress"], [1, "pinshot_watch"], [1, "optics"], [2, "appflow"], [2, "tileglide"], [2, "edge_glow"]]) {
                win.page = page
                wait(30)
                const button = findChild(win.contentItem, key)
                verify(button)
                verify(button.checked)
                let flick = button.parent
                while (flick && flick.contentY === undefined) flick = flick.parent
                if (flick && flick.contentHeight > flick.height) {
                    const pos = button.mapToItem(flick.contentItem, 0, button.height / 2)
                    flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, pos.y - flick.height / 2))
                    wait(30)
                }
                mouseClick(button)
                verify(!button.checked)
            }
            win.page = 2
            wait(30)
            const previewBtn = findChild(win.contentItem, "previewOptics")
            verify(previewBtn)
            let flick = previewBtn.parent
            while (flick && flick.contentY === undefined) flick = flick.parent
            if (flick && flick.contentHeight > flick.height) {
                flick.contentY = flick.contentHeight - flick.height
                wait(30)
            }
            mouseClick(previewBtn)
            compare(fake.previews, 1)
            verify(win.dirty)
            fake.fail=true
            win.request(true)
            verify(win.dirty)
            verify(!win.busy)
            verify(!!win.errorText)
            fake.fail=false
            win.request(true)
            verify(!win.dirty)
            compare(win.saved.options.gap,8)
            compare(win.saved.radius,16)
            verify(!win.saved.options.show_title)
            verify(!win.saved.magiclamp)
            verify(!win.saved.tilecorners)
            verify(!win.saved.options.split_pill)
            verify(!win.saved.options.task_progress)
            verify(!win.saved.pinshot_watch)
            verify(!win.saved.optics)
            verify(!win.saved.appflow)
            verify(!win.saved.tileglide)
            verify(!win.saved.options.edge_glow)
            verify(!win.saved.desktopdots)
            verify(!win.saved.options.battery_saver)
            win.request(false)
            compare(win.draft.options.gap,6)
        }
    }
}
