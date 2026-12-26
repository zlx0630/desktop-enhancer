pragma Singleton
import org.kde.plasma.workspace.dbus as DBus

// 每个 QML 引擎共用一条状态订阅。特效首次成功绘制后才减淡底色，退出和切换电池时自动恢复。
DBus.DBusServiceWatcher {
    busType: DBus.BusType.Session
    watchedService: "com.zlx.Desktop.Optics"
}
