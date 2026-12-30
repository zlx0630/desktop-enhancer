pragma Singleton
import QtQuick
import org.kde.plasma.workspace.dbus as DBus

// 同一引擎只订阅一次。按输出名称查询，未就绪和断屏时不借用另一屏的主色。
DBus.Properties {
    busType: DBus.BusType.Session
    service: "org.kde.plasmashell"
    path: "/DesktopEnhancer/Wallpaper"
    iface: "org.desktopenhancer.Desktop.Wallpaper"

    readonly property var colors: JSON.parse(properties["Colors"] || "{}")
    function accent(output: string): color {
        return colors[output] ?? "transparent"
    }
}
