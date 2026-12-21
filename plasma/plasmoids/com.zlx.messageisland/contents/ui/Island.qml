pragma ComponentBehavior: Bound
import QtQuick
import "core" as Core
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami

Rectangle {
    id: island
    Core.IslandCore { id: rules }
    required property Item anchorItem
    signal activate()
    // 悬停时同步暂停通知模型中的默认超时。
    readonly property bool inspecting: opened && pointer.containsMouse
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
    // Panel Colorizer 在时钟文字两侧分别额外绘制 12 或 14 像素的胶囊背景。
    readonly property bool small: anchorItem ? anchorItem.width < 120 : true
    readonly property int inset: small ? 12 : 14
    readonly property real edge: anchorItem?.parent ? anchorItem.x + anchorItem.width + anchorItem.parent.x + inset : 0
    readonly property real clockWidth: anchorItem ? anchorItem.width + 2 * inset : 0
    readonly property int textSize: small ? 14 : 16
    // 每秒移动 48 像素，使用展开后的可见宽度计算滚动距离
    readonly property int overflow: Math.max(0, Math.ceil(currentLine.overflow))
    // 当前正文横向位移，替换时保留上一条消息的滚动位置
    property real scrollX: 0
    // 新消息从下方进入，旧消息向上淡出
    property real swapProgress: 1
    // 根据实际长度延长停留，超长消息可悬停继续看
    readonly property int displayTime: rules.displayMs(scroll.duration)
    visible: progress > 0 && anchorItem !== null
    enabled: opened
    width: clockWidth + progress * Math.max(0, Math.min(edge - 25, small ? 374 : 432) - clockWidth)
    height: small ? 30 : 34
    x: edge - width
    y: parent ? Math.round((parent.height-height)/2) : 0
    radius: height/2
    color: "#101011"
    clip: true
    opacity: Math.min(1, progress * 4)
    Behavior on progress {
        NumberAnimation { duration: 240; easing.type: Easing.InOutCubic }
    }
    /**
     * 同一应用连续到达的消息显示合计数，计时从最后一条开始。
     */
    function present(key, app, sender, text, icon, canOpen) {
        // 1. 只对不同通知播放切换动画，保留旧内容直到淡出结束。
        const replace = opened && progress === 1 && key !== messageId
        if (replace) {
            previousLine.senderText = title
            previousLine.content = body
            previousLine.appIcon = iconName
            previousLine.stampText = currentLine.stampText
            previousLine.offset = scrollX
            swap.restart()
        }
        // 2. 同编号替换时保留计数。
        amount = rules.nextCount(opened ? amount : 0, client, app, key === messageId)
        messageId = key
        client = app
        title = sender
        body = text
        iconName = icon
        actionable = !!canOpen
        timeText = Qt.formatTime(new Date(), "HH:mm")
        // 3. 替换通知时从正文起点重新播放，悬停期间由离开事件重新计时。
        marquee.stop()
        scrollX = 0
        opened = true
        if (progress === 1) startScroll()
        if (!pointer.containsMouse) timeout.restart()
    }
    /**
     * 隐藏预览，淡出完成后不保留通知文本。
     */
    function dismiss() {
        timeout.stop()
        opened = false
    }
    onProgressChanged: {
        // 展开完成再开始滚动，避免动画过程中的窄宽度误触发短消息。
        if (opened && progress === 1) startScroll()
        if (!opened && progress === 0) {
            marquee.stop()
            scrollX = 0
            title = ""
            body = ""
            messageId = null
            iconName = ""
            client = ""
        }
    }
    /**
     * 收到长消息时从头滚动，鼠标已经悬停时也保持静止。
     */
    function startScroll() {
        if (overflow <= 0) return
        marquee.restart()
        if (inspecting) marquee.pause()
    }
    // 悬停时保留滚动位置，移出后接着读。
    onInspectingChanged: {
        if (!marquee.running) return
        if (inspecting) marquee.pause()
        else if (marquee.paused) marquee.resume()
    }
    NumberAnimation {
        id: swap
        target: island
        property: "swapProgress"
        from: 0
        to: 1
        duration: 205
        easing.type: Easing.OutCubic
        onFinished: {
            // 清除已退出画面的内容。
            previousLine.senderText = ""
            previousLine.content = ""
            previousLine.appIcon = ""
        }
    }
    Timer { id: timeout; interval: island.displayTime; onTriggered: island.dismiss() }
    SequentialAnimation {
        id: marquee
        loops: Animation.Infinite
        PropertyAction { target: island; property: "scrollX"; value: 0 }
        PauseAnimation { duration: 1150 }
        NumberAnimation {
            id: scroll
            target: island
            property: "scrollX"
            from: 0
            to: -island.overflow
            duration: rules.scrollMs(island.overflow)
        }
        PauseAnimation { duration: 1600 }
    }

    // 两行共用相同的排版，切换时仅更新位置与透明度。
    component MessageLine: Item {
        id: line
        // 预览的标题、正文、应用图标、时间和滚动位置
        property string senderText: ""
        property string content: ""
        property var appIcon: ""
        property string stampText: ""
        property real offset: 0
        readonly property real overflow: bodyText.implicitWidth - viewport.width
        width: island.width
        height: island.height
        Kirigami.Icon {
            id: icon
            anchors.left: parent.left
            anchors.leftMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            width: island.small ? 20 : 23
            height: width
            source: line.appIcon
            fallback: "notifications"
        }
        Text {
            id: sender
            anchors.left: icon.right
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, island.width * (line.content ? 0.27 : 0.60))
            text: line.senderText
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
            anchors.leftMargin: 12
            anchors.right: divider.left
            anchors.rightMargin: 10
            height: parent.height
            clip: true
            Text {
                id: bodyText
                objectName: line === currentLine ? "bodyText" : "previousBody"
                x: line.offset
                anchors.verticalCenter: parent.verticalCenter
                text: line.content
                textFormat: Text.PlainText
                color: "#dedede"
                font.family: Kirigami.Theme.defaultFont.family
                font.styleName: "Regular"
                font.pixelSize: island.textSize
            }
            // 仅在文字超出对应边界时渐隐，保证首尾字符完整。
            Rectangle {
                height: parent.height
                width: 15
                opacity: Math.min(1, -line.offset / width)
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: island.color }
                    GradientStop { position: 1; color: "#00101011" }
                }
            }
            Rectangle {
                anchors.right: parent.right
                height: parent.height
                width: 15
                opacity: Math.max(0, Math.min(1, (line.overflow + line.offset) / width))
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#00101011" }
                    GradientStop { position: 1; color: island.color }
                }
            }
        }
        Rectangle {
            id: divider
            anchors.right: stamp.left
            anchors.rightMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: 14
            color: "#4a4a4a"
        }
        Text {
            id: stamp
            anchors.right: parent.right
            anchors.rightMargin: 15
            anchors.verticalCenter: parent.verticalCenter
            color: "#c0c0c0"
            text: line.stampText
            font.family: Kirigami.Theme.defaultFont.family
            font.styleName: "Regular"
            font.pixelSize: island.textSize - 1
        }
    }
    MessageLine {
        id: previousLine
        visible: island.swapProgress < 1
        y: -height * island.swapProgress
        opacity: 1 - island.swapProgress
    }
    MessageLine {
        id: currentLine
        senderText: island.title
        content: island.body
        appIcon: island.iconName
        stampText: island.amount > 1 ? island.amount + " 条" : island.timeText
        offset: island.scrollX
        y: height * (1 - island.swapProgress)
        opacity: island.swapProgress * Math.max(0, (island.progress - 0.65)/0.35)
    }
    MouseArea {
        id: pointer
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: island.actionable ? Qt.PointingHandCursor : Qt.ArrowCursor
        onEntered: timeout.stop()
        onExited: if (island.opened) timeout.restart()
        onClicked: function(event) {
            if (event.button === Qt.RightButton) island.dismiss()
            else island.activate()
        }
        Controls.ToolTip {
            visible: pointer.containsMouse && island.opened
            delay: 380
            width: 380
            contentItem: Text {
                text: island.title + (island.body ? "\n" + island.body : "")
                textFormat: Text.PlainText
                color: "#fafafa"
                font.family: Kirigami.Theme.defaultFont.family
                font.styleName: "Regular"
                font.pixelSize: 15
                wrapMode: Text.Wrap
                maximumLineCount: 12
                elide: Text.ElideRight
            }
            background: Rectangle { radius: 12; color: "#f51b1b1c" }
        }
    }
}
