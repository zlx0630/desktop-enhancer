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
    // 最新未读来源类型："chat" 或 "system"
    property string latestUnreadTone: "system"
    Binding {
        target: clockStatus
        property: "unread"
        value: messages.history.unreadNotificationsCount
    }
    Binding {
        target: clockStatus
        property: "unreadTone"
        value: bridge.latestUnreadTone
    }
    Binding {
        target: clockStatus
        property: "inhibited"
        value: !!bridge.globals.inhibited
    }
    Connections {
        target: messages.history
        function onUnreadNotificationsCountChanged() { bridge.refreshUnreadTone() }
    }
    Connections {
        target: clockStatus
        function onRequestCenter() { bridge.openCenter() }
    }

    function classifyTone(entry, name) {
        return /feishu|lark|wechat|weixin|qq|telegram|slack|discord|dingtalk|element|signal|whatsapp|teams|mattermost/i
            .test((entry || "") + " " + (name || "")) ? "chat" : "system"
    }

    function refreshUnreadTone() {
        const model = messages.history
        const cutoff = model.lastRead instanceof Date && !isNaN(model.lastRead.getTime())
            ? model.lastRead : new Date(0)
        for (let row = 0; row < model.count; ++row) {
            const index = model.index(row, 0)
            const rawTime = model.data(index, NM.Notifications.UpdatedRole)
                         || model.data(index, NM.Notifications.CreatedRole)
            if (!(rawTime instanceof Date) || isNaN(rawTime.getTime())) continue
            if (rules.unread(!!model.data(index, NM.Notifications.ReadRole), rawTime, cutoff)) {
                latestUnreadTone = classifyTone(
                    model.data(index, NM.Notifications.DesktopEntryRole),
                    model.data(index, NM.Notifications.ApplicationNameRole))
                return
            }
        }
        latestUnreadTone = "system"
    }

    function toggleDoNotDisturb() {
        const settings = bridge.globals?.notificationSettings
        if (!settings) return
        if (bridge.globals.inhibited) {
            settings.notificationsInhibitedUntil = undefined
            if (typeof settings.revokeApplicationInhibitions === "function")
                settings.revokeApplicationInhibitions()
            settings.save()
        } else {
            const until = new Date()
            until.setFullYear(until.getFullYear() + 1)
            settings.notificationsInhibitedUntil = until
            settings.save()
        }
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
    // 仅在 defaultAction 未能主动切窗时兜底激活单个匹配窗口。
    property string pendingEntry: ""
    property string pendingName: ""
    Timer {
        id: fallbackActivate
        interval: 140
        onTriggered: {
            const entry = bridge.pendingEntry
            const name = bridge.pendingName
            bridge.pendingEntry = ""
            bridge.pendingName = ""
            if (!entry && !name) return
            const target = bridge.findWindow(entry, name)
            if (target && target !== bridge.windows.activeTask)
                bridge.windows.requestActivate(target)
        }
    }
    Connections {
        target: bridge.windows
        function onActiveTaskChanged() {
            // defaultAction 已经切到目标窗口时取消兜底激活，避免一次点击唤起两个不同应用。
            if (fallbackActivate.running) {
                fallbackActivate.stop()
                bridge.pendingEntry = ""
                bridge.pendingName = ""
            }
        }
    }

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
     * 消息列表与预览共用跳转入口。一次点击只派发一次动作，防止托盘把刚打开的窗口再次隐藏。
     * @param entry 通知的桌面应用标识
     * @param name 通知的应用名称
     * @param defaultAction 仍有效时由原生通知打开具体会话，过期或没有动作时传入 null
     * @return 已交给应用或桌面处理时返回 true，找不到目标时返回 false 供原入口展开阅读
     */
    function openApplication(entry, name, defaultAction) {
        // 1. 清理上一次未完成的兜底激活，防止连续点击叠加切换多个应用。
        fallbackActivate.stop()
        pendingEntry = ""
        pendingName = ""
        if (defaultAction) {
            // 2. 优先交给应用自身动作定位会话；若未切换前台窗口，140ms 后再兜底激活单个匹配窗口。
            defaultAction()
            if (entry || name) {
                pendingEntry = entry || ""
                pendingName = name || ""
                fallbackActivate.restart()
            }
        } else {
            // 3. 历史通知无可用动作时，优先激活已有窗口，其次再尝试唯一托盘项。
            const target = findWindow(entry, name)
            if (target) {
                windows.requestActivate(target)
            } else {
                const tray = center?.plasmoid?.containment
                const anchor = panel?.clockItem
                if (!anchor || !tray?.systemTrayModel || typeof tray.activate !== "function") return false
                const service = rules.trayService(tray.systemTrayModel, entry || "", name || "")
                if (!service) return false
                tray.activate(service, anchor.mapToGlobal(anchor.width / 2, anchor.height), anchor)
            }
        }
        // 4. 只有成功派发动作才收起列表。
        if (messages.opened) messages.dialog.visible = false
        return true
    }

    /**
     * 沿用已运行窗口的图标，找不到时再回退到通知提供的本地图标。
     * @param popup 预览或列表中的单条通知
     * @return 窗口图标、通知本地图标名或通用通知图标名
     */
    function appIcon(popup) {
        // 1. 同一轮展示的同应用通知共享窗口匹配结果。
        const entry = popup.desktopEntry
        const icon = rules.windowIcon(entry || "", popup.applicationName || "")
        if (icon) return icon

        // 2. 同一应用的各条通知可以提供不同图标，逐条回退。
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
        latestUnreadTone = classifyTone(popup.desktopEntry, name)
        bubble.present(popup.notificationId, popup.desktopEntry || name, title, body,
                       appIcon(popup), true)
        current = popup
        popup.visible = false
        if (old && old !== popup) Qt.callLater(function() { bridge.expire(old) })
    }
    /**
     * 点击当前预览时优先进入对应会话，无可用目标时打开未读列表。
     */
    function activate() {
        // 1. 动作执行后原通知可能被应用撤销，先记录所需字段。
        const popup = current
        if (!popup) return
        const key = popup.notificationId
        const activated = openApplication(popup.desktopEntry, popup.applicationName,
            popup.hasDefaultAction && popup.modelInterface ? () => popup.modelInterface.defaultActionInvoked() : null)
        // 2. 未找到目标时保留未读。原生回调可能已移除旧预览，不收起新到的通知。
        if (!activated) openCenter()
        if (current === popup) bubble.dismiss()
        // 3. 等原生弹窗完成过期处理再标记已读，防止其重写阅读状态。
        if (activated) Qt.callLater(function() { messages.history.markRead(key) })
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
