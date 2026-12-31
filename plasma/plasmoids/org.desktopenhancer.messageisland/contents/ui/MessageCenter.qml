pragma ComponentBehavior: Bound
import QtQuick
import "../../../../../desktop-enhancer/glass" as Material
import "core" as Core
import org.kde.kitemmodels as Models
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import org.kde.notificationmanager as NM

// 主屏时钟下的未读列表。只在展开时创建列表项，不另外保存通知内容。
Material.LiquidGlass {
    id: center
    Core.IslandCore { id: rules }
    // 由主屏适配器提供图标和纯文本转换
    required property var adapter
    // 弹窗关闭时释放列表，保留系统的阅读状态
    required property bool opened
    /**
     * 由主屏时钟持有的原生历史模型，收起时保留未读状态。
     */
    required property var history
    // 未读计数与时钟使用同一个历史模型
    readonly property int unread: history.unreadNotificationsCount
    // 与时钟和活动任务使用同一屏幕的壁纸色，深色玻璃上的小标记适当提亮。
    readonly property color accent: selectionColor(1, Kirigami.Theme.highlightColor)
    readonly property color marker: Qt.tint(accent, "#80ffffff")
    // 实色高亮上的文字按底色亮度切换深浅，保证浅色壁纸下清晰可读。
    function contrastInk(c: color): color {
        const light = 0.2126 * Math.pow(c.r, 2.2) + 0.7152 * Math.pow(c.g, 2.2) + 0.0722 * Math.pow(c.b, 2.2)
        return light > 0.185 ? "#060606" : "white"
    }
    readonly property color accentInk: contrastInk(center.accent)
    readonly property color accentSecondary: Qt.alpha(accentInk, 0.78)
    // 以通知编号记录当前展开项，防止插入新消息后展开错行
    property var expandedId: null
    // 全部已读后共用一个退场进度，0 表示未开始，1 表示已收起
    property real exitProgress: 0
    // 卡片错开滑出，最后 36% 的时间收起整个弹窗
    readonly property real collapse: Math.max(0, 1 - (1 - exitProgress) / 0.36)
    // 弹窗完全展开时提交一次圆角模糊，退场时恢复原背景
    blurWindow: true
    settled: opened && reveal === 1 && collapse === 0
    outlined: false
    glint: 0.76
    density: frosted ? 0.8 : 0.94
    // 内层直接叠加半透明色和柔光，避免重复叠加深色底或逐条请求窗口模糊。
    component InsetGlass: Material.LiquidGlass {
        outlined: false
        glint: 0.48
        Behavior on color {
            enabled: Kirigami.Units.shortDuration > 0
            ColorAnimation { duration: Kirigami.Units.shortDuration }
        }
    }
    // 每次打开由顶部轻微放大淡入
    property real reveal: 0
    // 防止在收起动画期间连续点击多张卡片触发多次应用切换。
    property bool opening: false
    signal dismiss()
    width: 432
    height: 68 + Math.min(470, Math.max(94, list.contentHeight))
    radius: 24
    Behavior on density { NumberAnimation { duration: Kirigami.Units.shortDuration } }
    enabled: !exitAnimation.running
    opacity: reveal * (1 - collapse)
    transformOrigin: Item.Top
    scale: 0.92 + 0.08 * reveal - 0.12 * collapse
    transform: Translate { y: -10 * (1 - center.reveal) - 20 * center.collapse }
    focus: opened
    Keys.onEscapePressed: dismiss()
    onOpenedChanged: {
        opening = false
        // 提前关闭时取消退场，避免延迟关闭下一次打开的列表。
        if (!opened) {
            enterAnimation.stop()
            reveal = 0
            exitAnimation.stop()
            expandedId = null
        } else {
            exitProgress = 0
            enterAnimation.restart()
            forceActiveFocus()
        }
    }
    NumberAnimation {
        id: enterAnimation
        target: center
        property: "reveal"
        from: 0
        to: 1
        duration: Math.round(Kirigami.Units.shortDuration * 2.1)
        easing.type: Easing.OutQuint
    }
    NumberAnimation {
        id: exitAnimation
        target: center
        property: "exitProgress"
        from: 0
        to: 1
        duration: Math.round(Kirigami.Units.shortDuration * 3.5)
        onFinished: center.dismiss()
    }

    // 每次打开时重新筛选未读。单条点开后保留到本次关闭，方便读完长消息。
    Models.KSortFilterProxyModel {
        id: inbox
        sourceModel: center.opened ? center.history : null
        dynamicSortFilter: false
        /**
         * 排除逐条点开的消息，以及上次全部已读之前收到的消息。
         */
        filterRowCallback: function(row) {
            const index = center.history.index(row, 0)
            const rawTime = center.history.data(index, NM.Notifications.UpdatedRole)
                         || center.history.data(index, NM.Notifications.CreatedRole)
            if (!(rawTime instanceof Date) || isNaN(rawTime.getTime())) return false
            const cutoff = center.history.lastRead instanceof Date && !isNaN(center.history.lastRead.getTime())
                ? center.history.lastRead : new Date(0)
            return rules.unread(!!center.history.data(index, NM.Notifications.ReadRole), rawTime, cutoff)
        }
    }

    /**
     * 从历史模型打开消息，已过期的通知通过已有窗口或托盘唤醒应用。
     * @param item 当前卡片的代理行，原始通知已移除时忽略本次点击
     */
    function openMessage(item) {
        if (opening) return
        // 1. 使用通知编号定位原始行，不能直接使用过滤后的列表行号。
        const key = item.notificationId
        const canOpen = item.hasDefaultAction && !item.expired
        const entry = item.desktopEntry
        const name = item.applicationName
        for (let row = 0; row < history.count; ++row) {
            const idx = history.index(row, 0)
            if (history.data(idx, NM.Notifications.IdRole) !== key) continue
            // 2. 先锁定本次点击并记录已读。关闭列表后代理行会立即销毁，后续只使用原始模型。
            opening = true
            history.setData(idx, true, NM.Notifications.ReadRole)
            const activated = adapter.openApplication(entry, name,
                canOpen ? () => history.invokeDefaultAction(idx, NM.Notifications.Close) : null)
            // 3. 找不到可唤醒的应用时解锁并保留卡片，仍能阅读完整正文。
            if (!activated) {
                opening = false
                expandedId = expandedId === key ? null : key
            }
            return
        }
    }

    Material.GlassText {
        id: heading
        x: 22
        y: 16
        text: qsTr("消息")
        color: "#f7f8f9"
        font.pixelSize: 19
    }
    InsetGlass {
        anchors.left: heading.right
        anchors.leftMargin: 9
        anchors.verticalCenter: heading.verticalCenter
        height: 21
        width: Math.max(23, countLabel.implicitWidth + 13)
        radius: 11
        color: Qt.alpha(center.accent, 0.78)
        visible: center.unread > 0
        Material.GlassText {
            id: countLabel
            anchors.centerIn: parent
            text: center.unread
            color: center.accentInk
            font.pixelSize: 13
        }
    }
    InsetGlass {
        id: focusButton
        readonly property bool focusedMode: !!(center.adapter?.globals?.inhibited)
        anchors.right: center.unread > 0 ? markAllButton.left : parent.right
        anchors.rightMargin: center.unread > 0 ? 8 : 14
        anchors.verticalCenter: heading.verticalCenter
        width: focusLabel.implicitWidth + 24
        height: 30
        radius: 15
        color: focusButton.focusedMode
            ? Qt.alpha("#7b6cf6", focusHit.pressed ? 0.85 : focusHit.containsMouse ? 0.72 : 0.56)
            : Qt.alpha(center.accent, focusHit.pressed ? 0.52 : focusHit.containsMouse ? 0.34 : 0.16)
        Material.GlassText {
            id: focusLabel
            anchors.centerIn: parent
            text: focusButton.focusedMode ? qsTr("专注中") : qsTr("免打扰")
            font.pixelSize: 13
            color: "white"
        }
        MouseArea {
            id: focusHit
            objectName: "focusToggle"
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: center.adapter?.toggleDoNotDisturb?.()
        }
    }
    InsetGlass {
        id: markAllButton
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: heading.verticalCenter
        width: allLabel.implicitWidth + 26
        height: 30
        radius: 15
        color: Qt.alpha(center.accent, allHit.pressed ? 0.76 : allHit.containsMouse ? 0.58 : 0.32)
        visible: center.unread > 0
        Material.GlassText {
            id: allLabel
            anchors.centerIn: parent
            text: qsTr("全部已读")
            font.pixelSize: 14
            color: (allHit.containsMouse || allHit.pressed) ? center.accentInk : "white"
        }
        MouseArea {
            id: allHit
            objectName: "markAll"
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                // 1. 按点击时刻标记已读，动画期间到达的新通知仍为未读。
                center.history.lastRead = undefined
                // 2. 只播放移除效果，保留 KDE 的历史记录。
                exitAnimation.start()
            }
        }
    }
    Material.GlassText {
        anchors.centerIn: list
        visible: list.count === 0
        text: qsTr("暂无未读消息")
        color: "#e1ebf6"
        font.pixelSize: 15
    }
    ListView {
        id: list
        objectName: "messages"
        x: 12
        y: 56
        width: parent.width - 24
        height: parent.height - 68
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        spacing: 8
        model: inbox
        HoverHandler { id: listReveal; target: null; blocking: false }
        Controls.ScrollBar.vertical: Controls.ScrollBar {
            width: 5
            policy: Controls.ScrollBar.AsNeeded
        }
        delegate: InsetGlass {
            id: card
            required property var model
            // 同时考虑单条已读状态和用户上一次点击全部已读的时间
            readonly property var timestamp: model.updated || model.created
            readonly property bool unread: rules.unread(model.read, timestamp, center.history.lastRead)
            readonly property bool expanded: center.expandedId === model.notificationId
            // 打开时卡片错峰轻微上浮，与「全部已读」错峰滑出形成对称手感。
            readonly property real enterDelay: Math.min(0.28, Math.max(0, y - list.contentY) / 900)
            readonly property real enter: Math.max(0, Math.min(1, (center.reveal - enterDelay) / Math.max(0.01, 1 - enterDelay)))
            // 只按可见位置错开退场，最下方卡片在总时长的 30% 以内开始移动
            readonly property real delay: Math.min(0.30, Math.max(0, y - list.contentY) / 1000)
            // 每张卡片的滑出时长与弹窗入场一致
            readonly property real slide: Math.max(0, Math.min(1, (center.exitProgress - delay) * 3.5 / 1.5))
            transform: Translate { x: card.width * 0.56 * card.slide * card.slide; y: (1 - card.enter) * 14 }
            opacity: card.enter * (1 - slide * slide)
            width: list.width
            height: copy.height + 24
            radius: 16
            // 展开阅读时保留本屏主色，指针从正文移到展开按钮时保持同一片高光。
            color: expanded ? center.accent : (hit.containsMouse || expandHit.containsMouse) ? Qt.alpha(center.marker, 0.15) : "#1c7a8594"
            revealHost: list
            revealPoint: listReveal.point.position
            revealActive: listReveal.hovered && !expanded
            revealColor: center.marker
            scale: hit.pressed ? 0.982 : 1
            Behavior on scale { NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic } }
            Kirigami.Icon {
                id: appIcon
                x: 14
                y: 14
                width: 30
                height: width
                source: center.adapter.appIcon(card.model)
                fallback: "notifications"
            }
            Column {
                id: copy
                x: 56
                y: 12
                width: parent.width - x - 34
                spacing: 3
                Item {
                    width: parent.width
                    height: 20
                    Material.GlassText {
                        anchors.left: parent.left
                        anchors.right: stamp.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: card.model.applicationName || qsTr("通知")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: card.expanded ? center.accentSecondary : "#e1ebf6"
                        font.pixelSize: 13
                    }
                    Material.GlassText {
                        id: stamp
                        anchors.right: parent.right
                        anchors.rightMargin: card.unread ? 16 : 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: Qt.formatDateTime(card.timestamp,
                              Qt.formatDate(card.timestamp) === Qt.formatDate(new Date()) ? "HH:mm" : "M/d HH:mm")
                        color: card.expanded ? center.accentSecondary : "#d8e1ed"
                        font.pixelSize: 12
                    }
                    Rectangle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: card.unread
                        height: 7
                        width: 7
                        radius: 4
                        color: center.marker
                    }
                }
                Material.GlassText {
                    width: parent.width
                    text: center.adapter.plain(card.model.summary)
                    visible: !!text && text !== card.model.applicationName
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: card.expanded ? 2147483647 : 1
                    elide: Text.ElideRight
                    color: card.expanded ? center.accentInk : "#f4f5f6"
                    font.pixelSize: 16
                }
                Material.GlassText {
                    width: parent.width
                    text: center.adapter.plain(card.model.body)
                    visible: !!text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: card.expanded ? 2147483647 : 2
                    elide: Text.ElideRight
                    color: card.expanded ? Qt.alpha(center.accentInk, 0.90) : "#e3eaf4"
                    font.pixelSize: 15
                    lineHeight: 1.14
                }
            }
            MouseArea {
                id: hit
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: center.openMessage(card.model)
            }
            // 单独保留在列表中阅读长消息的入口。
            MouseArea {
                id: expandHit
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: 34
                height: 34
                cursorShape: Qt.PointingHandCursor
                hoverEnabled: true
                onClicked: {
                    // 1. 展开或折叠本条通知，不切换桌面。
                    center.expandedId = card.expanded ? null : card.model.notificationId
                    // 2. 仅将当前阅读的消息标为已读。
                    if (card.unread) center.history.markRead(card.model.notificationId)
                }
                Kirigami.Icon {
                    anchors.centerIn: parent
                    width: 16
                    height: 16
                    source: "go-down-symbolic"
                    isMask: true
                    rotation: card.expanded ? 180 : 0
                    color: card.expanded ? center.accentInk : (expandHit.containsMouse ? center.marker : "#d8e1ed")
                    Behavior on rotation {
                        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
                    }
                }
            }
        }
    }
}
