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
    // 以通知编号记录当前展开项，防止插入新消息后展开错行
    property var expandedId: null
    // 全部已读后共用一个退场时钟，单位为毫秒
    property real exitTime: 0
    // 卡片滑出后，整个面板向顶部收起
    readonly property real collapse: Math.max(0, (exitTime - 310) / 180)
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
    signal dismiss()
    width: 432
    height: 68 + Math.min(470, Math.max(94, list.contentHeight))
    radius: 24
    Behavior on density { NumberAnimation { duration: 130 } }
    enabled: !exitAnimation.running
    opacity: reveal * (1 - collapse)
    transformOrigin: Item.Top
    scale: 0.92 + 0.08 * reveal - 0.12 * collapse
    transform: Translate { y: -10 * (1 - center.reveal) - 20 * center.collapse }
    focus: opened
    Keys.onEscapePressed: dismiss()
    onOpenedChanged: {
        // 提前关闭时取消退场，避免延迟关闭下一次打开的列表。
        if (!opened) {
            enterAnimation.stop()
            reveal = 0
            exitAnimation.stop()
            expandedId = null
        } else {
            exitTime = 0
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
        duration: 210
        easing.type: Easing.OutCubic
    }
    NumberAnimation {
        id: exitAnimation
        target: center
        property: "exitTime"
        from: 0
        to: 490
        duration: 490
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
            const time = center.history.data(index, NM.Notifications.UpdatedRole)
                      || center.history.data(index, NM.Notifications.CreatedRole)
            return rules.unread(center.history.data(index, NM.Notifications.ReadRole), time, center.history.lastRead)
        }
    }

    /**
     * 在关闭弹窗前保存通知索引和默认动作，已超时的通知按应用窗口跳转。
     */
    function openMessage(item) {
        // 1. 使用通知编号定位原始行，不能直接使用过滤后的列表行号。
        const key = item.notificationId
        const canOpen = item.hasDefaultAction && !item.expired
        const entry = item.desktopEntry
        const name = item.applicationName
        for (let row = 0; row < history.count; ++row) {
            const idx = history.index(row, 0)
            if (history.data(idx, NM.Notifications.IdRole) !== key) continue
            // 2. 先记录已读。关闭列表后代理行会立即销毁，后续只使用原始模型。
            history.setData(idx, true, NM.Notifications.ReadRole)
            const activated = adapter.activateWindow(entry, name)
            if (canOpen) {
                if (!activated) dismiss()
                history.invokeDefaultAction(idx, NM.Notifications.Close)
            } else if (!activated) {
                expandedId = expandedId === key ? null : key
            }
            return
        }
    }

    Text {
        id: heading
        x: 22
        y: 16
        text: qsTr("消息")
        color: "#f7f8f9"
        font.family: Kirigami.Theme.defaultFont.family
        font.pixelSize: 19
        font.weight: Font.DemiBold
    }
    InsetGlass {
        anchors.left: heading.right
        anchors.leftMargin: 9
        anchors.verticalCenter: heading.verticalCenter
        height: 21
        width: Math.max(23, countLabel.implicitWidth + 13)
        radius: 11
        color: "#5540ae8a"
        visible: center.unread > 0
        Text {
            id: countLabel
            anchors.centerIn: parent
            text: center.unread
            color: "#c4ffe7"
            font.family: Kirigami.Theme.defaultFont.family
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
    }
    InsetGlass {
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: heading.verticalCenter
        width: allLabel.implicitWidth + 26
        height: 30
        radius: 15
        color: allHit.pressed ? "#506ad6af" : allHit.containsMouse ? "#356ad6af" : "#186ad6af"
        visible: center.unread > 0
        Text {
            id: allLabel
            anchors.centerIn: parent
            text: qsTr("全部已读")
            font.family: Kirigami.Theme.defaultFont.family
            font.pixelSize: 14
            font.styleName: "Medium"
            color: "#aff5da"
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
    Text {
        anchors.centerIn: list
        visible: list.count === 0
        text: qsTr("暂无未读消息")
        color: "#e1ebf6"
        font.family: Kirigami.Theme.defaultFont.family
        font.pixelSize: 15
        font.styleName: "Regular"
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
            // 按当前可见位置从上至下错开退场，滚动到历史深处也无需额外等待
            readonly property real delay: Math.min(150, Math.max(0, y - list.contentY) * 0.46)
            // 每张卡片用 210 毫秒向右滑出并淡去
            readonly property real slide: Math.max(0, Math.min(1, (center.exitTime - delay) / 210))
            transform: Translate { x: card.width * 0.56 * card.slide * card.slide }
            opacity: 1 - slide * slide
            width: list.width
            height: copy.height + 24
            radius: 16
            // 展开阅读时保留本屏主色，指针从正文移到展开按钮时保持同一片高光。
            color: expanded ? selectionColor(1, "#2179d8c4") : (hit.containsMouse || expandHit.containsMouse) ? "#19ffffff" : "#0effffff"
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
                    Text {
                        anchors.left: parent.left
                        anchors.right: stamp.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: card.model.applicationName || qsTr("通知")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: "#e1ebf6"
                        font.family: Kirigami.Theme.defaultFont.family
                        font.pixelSize: 13
                        font.styleName: "Medium"
                    }
                    Text {
                        id: stamp
                        anchors.right: parent.right
                        anchors.rightMargin: card.unread ? 16 : 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: Qt.formatDateTime(card.timestamp,
                              Qt.formatDate(card.timestamp) === Qt.formatDate(new Date()) ? "HH:mm" : "M/d HH:mm")
                        color: "#d8e1ed"
                        font.family: Kirigami.Theme.defaultFont.family
                        font.pixelSize: 12
                        font.styleName: "Regular"
                    }
                    Rectangle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: card.unread
                        height: 7
                        width: 7
                        radius: 4
                        color: "#83f1c7"
                    }
                }
                Text {
                    width: parent.width
                    text: center.adapter.plain(card.model.summary)
                    visible: !!text && text !== card.model.applicationName
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: card.expanded ? 2147483647 : 1
                    elide: Text.ElideRight
                    color: "#f4f5f6"
                    font.family: Kirigami.Theme.defaultFont.family
                    font.weight: Font.DemiBold
                    font.pixelSize: 16
                }
                Text {
                    width: parent.width
                    text: center.adapter.plain(card.model.body)
                    visible: !!text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: card.expanded ? 2147483647 : 2
                    elide: Text.ElideRight
                    color: "#e3eaf4"
                    font.family: Kirigami.Theme.defaultFont.family
                    font.pixelSize: 15
                    font.styleName: "Regular"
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
                    color: expandHit.containsMouse ? "#aff5da" : "#d8e1ed"
                    Behavior on rotation {
                        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
                    }
                }
            }
        }
    }
}
