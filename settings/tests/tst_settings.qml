import QtQuick
import QtTest
import "../qt" as Settings

Item {
    QtObject {
        id: fake
        signal completed(var values, string error)
        property bool fail: false
        function request(changes) {
            const values={radius:12,inactive:12,blur:true,magiclamp:true,options:{
                gap:6, previous_gap:6, tiling:true, follow_pointer:true, fit_margins:true, raise_on_move:true,
                show_title:true, message_island:true, draginset:true, screenpass:true, softfocusrise:true,
                wallfocus:true,battery_saver:true,fullscreen_saver:true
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
            verify(!win.saved.options.battery_saver)
            win.request(false)
            compare(win.draft.options.gap,6)
        }
    }
}
