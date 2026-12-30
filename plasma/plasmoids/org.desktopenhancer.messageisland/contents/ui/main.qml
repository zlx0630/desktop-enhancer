pragma ComponentBehavior: Bound
import QtQuick
import "core" as Core
import QtQuick.Layouts
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasmoid
import org.kde.kirigami as Kirigami

PlasmoidItem {
    id: root

    // 编辑时显示组件入口，平时不占用面板空间。
    readonly property bool editing: Plasmoid.containment.corona?.editMode ?? false
    Plasmoid.status: editing ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.HiddenStatus
    preferredRepresentation: compactRepresentation
    compactRepresentation: Kirigami.Icon { source: "notifications" }

    // 使用原生时钟定位，面板移动或任务数量变化时自动跟随。
    readonly property Item grid: {
        let item = root.parent
        while (item && !(item instanceof GridLayout)) item = item.parent
        return item
    }
    readonly property Item clockItem: {
        if (!grid) return null
        for (const item of grid.children) {
            if (item.applet?.plasmoid?.pluginName === "org.kde.plasma.digitalclock") return item
        }
        return null
    }
    // Plasma 将主屏排在索引 0，主屏变更时同步切换通知入口。
    readonly property bool primaryPanel: Plasmoid.containment.screen === 0
    // 关闭灵动岛时释放通知桥，桥析构时将当前消息交回 KDE。
    Core.IslandCore { id: settings }
    // 等托盘注册后只在主屏实例化预览、时钟入口和通知中心。
    Timer {
        interval: 1500
        running: true
        onTriggered: bridge.source = "PopupBridge.qml"
    }
    Loader {
        id: bridge
        readonly property Item hostPanel: root
        active: root.primaryPanel && settings.enabled
    }
}
