pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import org.kde.plasma.core as PlasmaCore
import org.kde.notificationmanager as NM

// 历史模型供时钟和预览共用，弹窗及其图形资源仅在展开时加载。
Loader {
    id: popup
    active: false
    /**
     * 主屏通知桥提供原生设置、时钟位置和应用跳转能力。
     */
    required property var adapter
    /**
     * 弹窗关闭时同样允许时钟读取未读数，预览点击后按编号标记已读。
     */
    readonly property alias history: historyModel
    /**
     * 原生窗口实际可见时才抑制新的气泡预览。
     */
    readonly property bool opened: !!dialog?.visible
    /**
     * 加载器释放后为空，原生窗口只在打开消息列表时存在。
     */
    readonly property PlasmaCore.Dialog dialog: item as PlasmaCore.Dialog
    // 只把已创建的原生窗口提供给通知模型，关闭后解除引用。
    onLoaded: historyModel.window = item

    /**
     * 点击时钟时按需创建弹窗，重复点击则关闭当前窗口。
     */
    function toggle() {
        // 1. 在释放回调执行前再次点击时复用现有窗口。
        if (opened) {
            dialog.visible = false
            return
        }
        // 2. 同步构造列表，确保激活请求使用本次点击的输入事件。
        active = true
        if (!dialog) return
        dialog.visible = true
        dialog.requestActivate()
    }

    /**
     * 等本次通知的点击动作执行完再释放窗口，快速重开时保留新会话。
     */
    function releaseClosed() {
        if (opened) return
        historyModel.window = null
        active = false
    }

    NM.Notifications {
        id: historyModel
        // 继承用户在 KDE 中选择的历史记录范围和免打扰规则
        readonly property var settings: popup.adapter.globals.notificationSettings
        showExpired: true
        showDismissed: true
        showJobs: false
        sortMode: NM.Notifications.SortByDate
        sortOrder: Qt.DescendingOrder
        groupMode: NM.Notifications.GroupDisabled
        ignoreBlacklistDuringInhibition: true
        blacklistedDesktopEntries: settings.historyBlacklistedApplications
        blacklistedNotifyRcNames: settings.historyBlacklistedServices
        urgencies: NM.Notifications.CriticalUrgency | NM.Notifications.NormalUrgency
                   | (settings.lowPriorityHistory ? NM.Notifications.LowUrgency : 0)
        /**
         * 只对当前历史列表中的指定通知设置已读，保留原通知和其他应用的记录。
         * @param key 原始通知编号
         * @return 找到该通知且状态已写入时返回 true
         */
        function markRead(key) {
            for (let row = 0; row < historyModel.count; ++row) {
                const index = historyModel.index(row, 0)
                if (String(historyModel.data(index, NM.Notifications.IdRole)) === String(key))
                    return historyModel.setData(index, true, NM.Notifications.ReadRole)
            }
            return false
        }
    }

    sourceComponent: PlasmaCore.Dialog {
        id: popupWindow
        visualParent: popup.adapter.panel?.clockItem ?? null
        type: PlasmaCore.Dialog.AppletPopup
        location: PlasmaCore.Types.TopEdge
        backgroundHints: PlasmaCore.Dialog.NoBackground
        hideOnWindowDeactivate: true
        visible: false
        // 失焦、Esc 和全部已读都经由同一条关闭路径。
        onVisibleChanged: {
            if (!visible) Qt.callLater(popup.releaseClosed)
        }
        mainItem: Item {
            width: messages.width + 36
            height: messages.height + 30
            MessageCenter {
                id: messages
                x: 18
                y: 7
                frosted: glassLoader.activeBlur
                adapter: popup.adapter
                history: historyModel
                opened: popupWindow.visible
                onDismiss: popupWindow.visible = false
            }
            RectangularShadow {
                anchors.fill: messages
                z: -1
                radius: messages.radius
                blur: 18
                offset: Qt.vector2d(0, 6)
                color: "#52000000"
                opacity: messages.opacity
                scale: messages.scale
                transformOrigin: Item.Top
            }
            Loader {
                id: glassLoader
                readonly property var effect: item
                readonly property bool activeBlur: effect?.applied ?? false
                Component.onCompleted: setSource("GlassLayer.qml", {surface: messages})
            }
        }
    }
}
