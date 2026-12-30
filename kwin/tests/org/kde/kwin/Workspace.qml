pragma Singleton
import QtQuick
QtObject {
    property point cursorPos: Qt.point(0,0)
    property var stackingOrder: []
    property var desktops: []
    property var activeWindow: null
    property var screens: [1,2]
    property int raised: 0
    signal windowActivated()
    signal currentDesktopChanged()
    signal windowAdded(var win)
    function isEffectActive(name) { return false }
    function currentDesktopForScreen(output) { return output }
    function raiseWindow(w) { ++raised }
    function clientArea(type, screen, desktop) { return Qt.rect(6,40,988,605) }
}
