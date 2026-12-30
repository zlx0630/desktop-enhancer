pragma Singleton
import org.kde.plasma.workspace.dbus as DBus

// 每个 QML 引擎共用一条状态订阅。特效首次成功绘制后才减淡底色，服务注销时恢复底色。
DBus.DBusServiceWatcher {
    busType: DBus.BusType.Session
    watchedService: "org.desktopenhancer.Desktop.Optics"
}
