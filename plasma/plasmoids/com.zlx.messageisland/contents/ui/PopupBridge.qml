import QtQuick
import "core" as Core
import org.kde.notificationmanager as NM
import plasma.applet.org.kde.plasma.notifications as Native

Item {
    id: bridge
    Core.IslandCore { id: rules }
    // 由所在面板的加载器绑定，任一组件缺失时使用 KDE 原生弹窗。
    property var panel: parent?.hostPanel ?? null
    UnreadClock {
        objectName: "messageIslandClock"
        anchorItem: bridge.panel?.clockItem ?? null
        preview: bubble
        available: !!bridge.panel?.primaryPanel && !bridge.panel?.editing
        parent: bridge.panel?.grid?.parent ?? bridge.panel
        z: 9998
        id: clockStatus
    }
    Island {
        id: bubble
        parent: bridge.panel?.grid?.parent ?? bridge.panel
        anchorItem: bridge.panel?.clockItem ?? null
        z: 9999
    }
    // 只持有当前预览的原生通知，动作与历史记录仍交给 Plasma 管理。
    property var current: null
    readonly property var globals: Native.Globals
    readonly property var popups: globals.popupInstantiator
    // 用户主动打开系统托盘时避免重复展示
    readonly property var center: globals.plasmoidItems.find(item => item?.plasmoid?.containment?.screen === 0)
                                  ?? globals.plasmoidItem
    Binding {
        target: clockStatus
        property: "unread"
        value: messages.history.unreadNotificationsCount
    }
    Connections {
        target: clockStatus
        function onRequestCenter() { bridge.openCenter() }
    }

    MessagePopup {
        id: messages
        adapter: bridge
    }
    /**
     * 仅从主屏时钟展开自定义列表，关闭时保持逐条未读状态。
     */
    function openCenter() {
        if (!panel?.primaryPanel || panel.editing || !panel.clockItem?.visible) return
        messages.toggle()
    }
    /**
     * 直接读取标题共用的任务源，保留其他虚拟桌面和最小化窗口。
     */
    readonly property var windows: rules.taskSource

    /**
     * 根据通知定位窗口。Rust 从所有屏幕和虚拟桌面的任务中选择最优项。
     * @param entry 桌面应用标识
     * @param name 应用名称
     * @return 原始任务索引，未找到时返回 null
     */
    function findWindow(entry, name) {
        const row = rules.windowRow(windows, entry || "", name || "")
        return row < 0 ? null : windows.index(row, 0)
    }

    /**
     * 使用任务栏的窗口激活接口，由 KWin 切换到窗口所在的桌面并还原最小化。
     */
    function activateWindow(entry, name) {
        const target = findWindow(entry, name)
        if (!target) return false
        if (messages.opened) messages.dialog.visible = false
        windows.requestActivate(target)
        return true
    }

    /**
     * 沿用已运行窗口的图标，找不到时再回退到通知提供的本地图标。
     */
    function appIcon(popup) {
        const entry = popup.desktopEntry
        const target = findWindow(entry, popup.applicationName)
        if (target) {
            const icon = windows.data(target, Qt.DecorationRole)
            if (icon) return icon
        }
        for (const name of [popup.applicationIconName, popup.iconName, entry]) {
            if (typeof name === "string" && name && !name.includes("://")) return name
        }
        return "notifications"
    }

    /**
     * @param value 应用提供的通知正文或标题
     * @return 适合直接显示的单行文本
     */
    function plain(value) {
        return rules.plain(String(value || ""))
    }
    /**
     * @param popup KDE 原生弹窗
     * @return Rust 根据通知能力决定是否交由灵动岛展示
     */
    function eligible(popup) {
        return !!popup && rules.eligible({
            message: popup.type === NM.Notifications.NotificationType,
            critical: popup.urgency === NM.Notifications.CriticalUrgency,
            interactive: popup.hasReplyAction || popup.actionNames.length > 0,
            persistent: popup.resident || popup.timeout === 0,
            inhibited: globals.inhibited,
            hasText: !!(popup.summary || popup.body)
        })
    }
    /**
     * 通过原生的超时处理保留历史和通知动作。
     */
    function expire(popup) {
        if (!popup) return
        for (let i = 0; i < popups.count; i++) {
            if (popups.objectAt(i) === popup) {
                popup.expired()
                return
            }
        }
    }
    /**
     * 保持单个展示位置，新通知替换旧预览后再结束旧弹窗，避免修改正在遍历的模型。
     */
    function present(popup) {
        // 1. 只在主屏时钟上接管普通通知，已打开列表时直接更新列表。
        if (!panel || !bubble || !panel.clockItem?.visible || panel.editing || !eligible(popup)) return
        if (!panel.primaryPanel || center?.expanded) return
        if (messages.opened) {
            popup.visible = false
            Qt.callLater(function() { bridge.expire(popup) })
            return
        }
        const old = current
        const name = popup.applicationName
        const title = plain(popup.summary) || name
        const body = plain(popup.body)
        // 2. 使用原始通知编号与桌面条目合并，不依赖应用名白名单。
        bubble.present(popup.notificationId, popup.desktopEntry || name, title, body,
                       appIcon(popup), true)
        current = popup
        popup.visible = false
        if (old && old !== popup) Qt.callLater(function() { bridge.expire(old) })
    }
    /**
     * 激活已运行的应用，同时保留原通知打开具体会话的默认动作。
     */
    function activate() {
        // 1. 动作执行后原通知可能被应用撤销，先记录所需字段。
        const popup = current
        if (!popup) return
        const key = popup.notificationId
        const canOpen = popup.hasDefaultAction
        const activated = activateWindow(popup.desktopEntry, popup.applicationName)
        // 2. 无动作且未找到窗口时保留未读，展开消息列表供阅读。
        if (canOpen) popup.modelInterface.defaultActionInvoked()
        else if (!activated) openCenter()
        bubble.dismiss()
        // 3. 等原生弹窗完成过期处理再标记已读，防止其重写阅读状态。
        if (activated || canOpen) Qt.callLater(function() { messages.history.markRead(key) })
    }
    Connections {
        target: bridge.popups
        function onObjectAdded(index, object) {
            bridge.present(object)
        }
        function onObjectRemoved(index, object) {
            if (bridge.current === object) {
                bridge.current = null
                bubble.dismiss()
            }
        }
    }
    Connections {
        target: bridge.current
        ignoreUnknownSignals: true
        // Plasma 在多条通知重排时会重新显示窗口，当前胶囊仍只占一个位置。
        function onVisibleChanged() {
            if (bridge.current?.visible) bridge.current.visible = false
        }
        function onUpdatedChanged() {
            if (bridge.current) bridge.present(bridge.current)
        }
        function onUrgencyChanged() {
            if (bridge.current && !bridge.eligible(bridge.current)) {
                const popup = bridge.current
                bridge.current = null
                bubble.dismiss()
                popup.visible = true
            }
        }
    }
    Connections {
        target: bubble ?? null
        function onActivate() { bridge.activate() }
        function onOpenedChanged() {
            if (bubble.opened || !bridge.current) return
            const popup = bridge.current
            bridge.current = null
            Qt.callLater(function() { bridge.expire(popup) })
        }
    }
    Connections {
        target: bridge.globals
        function onInhibitedChanged() {
            if (bridge.globals.inhibited && bridge.current) bubble.dismiss()
        }
    }
    Component.onDestruction: {
        const popup = current
        current = null
        if (popup) popup.visible = true
    }
}
