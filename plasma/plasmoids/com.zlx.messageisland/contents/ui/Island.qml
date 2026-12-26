pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import "../../../../../desktop-enhancer/glass" as Material
import "core" as Core
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami

Item {
    id: island
    Core.IslandCore { id: rules }
    required property Item anchorItem
    signal activate()
    // 鼠标停在摘要或完整正文上时，保留这条通知。
    readonly property bool inspecting: opened && (pointer.containsMouse || detailHover.hovered)
    // 本次展开使用的通知信息，收起后清除。
    property var messageId: null
    property string client: ""
    property string title: ""
    property string body: ""
    property var iconName: ""
    property string timeText: ""
    property bool actionable: false
    property int amount: 0
    property bool opened: false
    // 展开进度同时驱动宽度和淡入；右边缘固定，避免碰到任务图标。
    property real progress: opened ? 1 : 0
    // 沿用时钟两侧的胶囊边距，通知只向左展开。
    readonly property bool small: anchorItem ? anchorItem.width < 120 : true
    // 由本屏玻璃组件给出边距和可用空间，独立安装时沿用时钟宽度
    readonly property Item glassFace: anchorItem?.children.find(
        item => item.objectName === "panelClockGlass" && item.visible) ?? null
    // 时钟两侧的实际边距，单位为逻辑像素
    readonly property int inset: glassFace?.inset ?? (small ? 12 : 14)
    readonly property real edge: anchorItem?.parent ? anchorItem.x + anchorItem.width + anchorItem.parent.x + inset : 0
    readonly property real clockWidth: anchorItem ? anchorItem.width + 2 * inset : 0
    readonly property int textSize: small ? 14 : 16
    // 只使用时钟和标题之间的空隙，窄屏优先显示正文
    readonly property real limit: Math.max(clockWidth, Math.min(glassFace?.capacity ?? (edge - 25), small ? 374 : 432))
    // 空间只够一行短文时，暂时让出时间戳的位置
    readonly property bool compact: limit < 212
    property real contentWidth: Math.min(limit, Math.max(clockWidth, Math.ceil(line.naturalWidth)))
    Behavior on contentWidth {
        enabled: island.opened && island.progress === 1 && Kirigami.Units.shortDuration > 0
        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
    }
    // 摘要保持静止，仍按展开后省略的文字宽度给出 8 到 20 秒阅读时间。
    readonly property int overflow: Math.max(0, Math.ceil(line.naturalWidth - limit))
    readonly property int displayTime: rules.displayMs(rules.scrollMs(overflow))
    visible: progress > 0 && anchorItem !== null
    enabled: opened
    width: clockWidth + progress * (Math.min(contentWidth, limit) - clockWidth)
    height: small ? 30 : 34
    x: edge - width
    y: parent ? Math.round((parent.height-height)/2) : 0
    // 内置面板只绘制一次时钟背景，独立预览使用同一材质。
    Material.LiquidGlass {
        anchors.fill: parent
        visible: !island.glassFace
        density: 0.89
    }
    clip: true
    opacity: Math.min(1, progress * 4)
    Behavior on progress {
        enabled: Kirigami.Units.shortDuration > 0
        NumberAnimation { duration: 240; easing.type: Easing.InOutCubic }
    }
    /**
     * 同一应用连续到达的消息显示合计数，计时从最后一条开始。
     * @param key 原始通知编号，同编号更新不重复计数。
     * @param app 来源应用标识。
     * @param sender 发送人或通知标题。
     * @param text 完整纯文本正文。
     * @param icon 来源应用图标。
     * @param canOpen 是否允许直接打开消息。
     */
    function present(key, app, sender, text, icon, canOpen) {
        // 1. 在更新编号前区分新通知和原位更新，保留同一条消息的阅读位置。
        const same = key === messageId
        const replace = opened && progress === 1 && !same && text && text !== body
        if (!same) {
            detailView.cancelFlick()
            detailView.contentY = 0
        }
        amount = rules.nextCount(opened ? amount : 0, client, app, same)
        messageId = key
        client = app
        title = sender
        body = text
        iconName = icon
        actionable = !!canOpen
        timeText = Qt.formatTime(new Date(), "HH:mm")
        // 2. 新正文只淡入一次，图标和发送人不参与切换动画。
        fade.stop()
        bodyText.opacity = 1
        if (replace && Kirigami.Units.shortDuration > 0) fade.start()
        opened = true
        if (!inspecting) timeout.restart()
    }
    /**
     * 隐藏预览，淡出完成后不保留通知文本。
     */
    function dismiss() {
        timeout.stop()
        opened = false
    }
    onProgressChanged: {
        // 退出动画结束后清除摘要和悬停窗口里的消息。
        if (!opened && progress === 0) {
            title = ""
            body = ""
            messageId = null
            iconName = ""
            client = ""
        }
    }
    // 离开摘要和全文窗口后，重新给予一次完整的阅读时间。
    onInspectingChanged: {
        if (inspecting) timeout.stop()
        else if (opened) timeout.restart()
    }
    NumberAnimation {
        id: fade
        target: bodyText
        property: "opacity"
        from: 0.2
        to: 1
        duration: Kirigami.Units.shortDuration
        easing.type: Easing.OutCubic
    }
    Timer { id: timeout; interval: island.displayTime; onTriggered: island.dismiss() }
    Item {
        id: line
        anchors.fill: parent
        opacity: Math.max(0, (island.progress - 0.65)/0.35)
        // 先给图标和时间留位，按标题与正文的自然宽度确定展开终点。
        readonly property real fixedWidth: icon.anchors.leftMargin + icon.width + sender.anchors.leftMargin
            + viewport.anchors.leftMargin + viewport.anchors.rightMargin
            + divider.width + divider.anchors.rightMargin + stamp.width + stamp.anchors.rightMargin
        readonly property real senderWidth: Math.min(sender.implicitWidth, island.limit * (island.body ? 0.27 : 0.60))
        readonly property real naturalWidth: fixedWidth + senderWidth + bodyText.implicitWidth
        Kirigami.Icon {
            id: icon
            anchors.left: parent.left
            anchors.leftMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            width: island.small ? 20 : 23
            height: width
            source: island.iconName
            fallback: "notifications"
        }
        Text {
            id: sender
            anchors.left: icon.right
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(line.senderWidth, Math.max(0, island.width - line.fixedWidth))
            text: island.title
            textFormat: Text.PlainText
            color: "white"
            elide: Text.ElideRight
            font.family: Kirigami.Theme.defaultFont.family
            font.weight: Font.DemiBold
            font.pixelSize: island.textSize
        }
        Item {
            id: viewport
            anchors.left: sender.right
            anchors.leftMargin: island.body ? 12 : 0
            anchors.right: divider.left
            anchors.rightMargin: 10
            height: parent.height
            clip: true
            Text {
                id: bodyText
                objectName: "bodyText"
                width: Math.max(0, parent.width)
                anchors.verticalCenter: parent.verticalCenter
                text: island.body
                textFormat: Text.PlainText
                maximumLineCount: 1
                elide: Text.ElideRight
                color: "#f6fbff"
                font.family: Kirigami.Theme.defaultFont.family
                font.styleName: "Regular"
                font.pixelSize: island.textSize
            }
        }
        Rectangle {
            id: divider
            anchors.right: stamp.left
            anchors.rightMargin: island.compact ? 0 : 11
            anchors.verticalCenter: parent.verticalCenter
            width: island.compact ? 0 : 1
            height: 14
            color: "#62e2f5ff"
        }
        Text {
            id: stamp
            anchors.right: parent.right
            anchors.rightMargin: island.compact ? 0 : 15
            visible: !island.compact
            width: island.compact ? 0 : implicitWidth
            anchors.verticalCenter: parent.verticalCenter
            color: "#f0f9ff"
            text: island.amount > 1 ? island.amount + " 条" : island.timeText
            font.family: Kirigami.Theme.defaultFont.family
            font.styleName: "Regular"
            font.pixelSize: island.textSize - 1
        }
    }
    // 提示窗口由 Plasma 在顶栏外定位，正文高度不受面板限制。
    PlasmaCore.ToolTipArea {
        id: pointer
        objectName: "previewTip"
        anchors.fill: parent
        active: island.opened
        interactive: true
        location: PlasmaCore.Types.TopEdge
        // 仅在完整正文超过可读高度时允许手动滚动，不截掉尾部。
        mainItem: Flickable {
            id: detailView
            implicitWidth: 360
            implicitHeight: Math.min(detail.implicitHeight, island.Screen.height * 0.5)
            contentWidth: width
            contentHeight: detail.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            HoverHandler { id: detailHover }
            Controls.ScrollBar.vertical: Controls.ScrollBar {
                width: 5
                policy: Controls.ScrollBar.AsNeeded
            }
            Text {
                id: detail
                objectName: "messageDetail"
                width: Math.max(0, detailView.width - 9)
                text: island.title + (island.body ? "\n" + island.body : "")
                textFormat: Text.PlainText
                Kirigami.Theme.colorSet: Kirigami.Theme.Tooltip
                color: Kirigami.Theme.textColor
                font.family: Kirigami.Theme.defaultFont.family
                font.styleName: "Regular"
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: island.actionable ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: function(event) {
                if (event.button === Qt.RightButton) island.dismiss()
                else island.activate()
            }
        }
    }
}
