pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Effects
import "../../../../../desktop-enhancer/glass" as Material
import "../../../../../desktop-enhancer/glass/palette" as Palette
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
    // 新消息展开时从右向左掠过一道壁纸色流光，动画结束后零开销。
    property real arrivalSweep: 0
    readonly property color sheenAccent: {
        const base = Palette.Wallpaper.accent(Screen.name)
        return base.a > 0 ? base : Kirigami.Theme.highlightColor
    }
    // 沿用时钟两侧的胶囊边距，通知只向左展开。
    readonly property bool small: anchorItem ? anchorItem.width < 120 : true
    // 由本屏玻璃组件给出边距和可用空间，独立安装时沿用时钟宽度
    readonly property Item glassFace: anchorItem?.children.find(
        item => item?.objectName === "panelClockGlass" && item.visible) ?? null
    // 时钟两侧的实际边距，单位为逻辑像素
    readonly property int inset: glassFace?.inset ?? (small ? 12 : 14)
    readonly property real edge: anchorItem?.parent ? anchorItem.x + anchorItem.width + anchorItem.parent.x + inset : 0
    readonly property real clockWidth: anchorItem ? anchorItem.width + 2 * inset : 0
    readonly property int textSize: small ? 14 : 16
    // 只使用时钟和标题之间的空隙，窄屏优先显示正文
    readonly property real limit: Math.max(clockWidth, Math.min(glassFace?.capacity ?? (edge - 25), small ? 374 : 432))
    // 空间只够一行短文时，暂时让出时间戳的位置
    readonly property bool compact: limit < 212
    // 只借出完全展开的时间栏。窄屏或收放途中保留系统调节提示。
    readonly property Item meterSlot: opened && progress === 1 && !compact ? stamp : null
    property real contentWidth: Math.min(limit, Math.max(clockWidth, Math.ceil(line.naturalWidth)))
    Behavior on contentWidth {
        enabled: island.opened && island.progress === 1 && Kirigami.Units.shortDuration > 0
        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
    }
    // 用展开后的宽度判断是否需要滚动，胶囊伸缩时不改变阅读节奏
    readonly property int overflow: body ? Math.max(0, Math.ceil(line.naturalWidth - limit)) : 0
    readonly property bool scrollable: overflow > 0 && Kirigami.Units.shortDuration > 0
    // 溢出较少时保持舒适慢滚，超长正文适度提速减少拖沓感。
    readonly property int travelMs: overflow > 320
        ? Math.round(rules.scrollMs(overflow) * 0.80) : rules.scrollMs(overflow)
    readonly property int rampMs: Math.min(360, travelMs)
    readonly property real rampPart: rampMs / (2 * travelMs)
    // 静态消息阅读进度（1 → 0），与底部微光丝共用。
    property real staticProgress: 1
    // 滚动时给首尾留足阅读时间，静态预览仍按原有时限收起
    readonly property int displayTime: scrollable ? lead.duration + travelMs + rampMs + tail.duration
                                                 : rules.displayMs(travelMs)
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
        id: resizing
        enabled: Kirigami.Units.shortDuration > 0
        // 收放中途被新消息或关闭操作打断时，从当前宽度用半程时间接续。
        property bool reversing: false
        onTargetValueChanged: reversing = island.progress > 0 && island.progress < 1
        NumberAnimation {
            duration: Math.round(Kirigami.Units.shortDuration * (resizing.reversing ? 0.85 : 1.75))
            easing.type: island.opened ? Easing.OutQuint : Easing.InOutCubic
        }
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
        const same = opened && key === messageId
        const replace = opened && progress === 1 && text && text !== body
        if (!same) {
            detailView.cancelFlick()
            detailView.contentY = 0
        }
        // 2. 新消息或正文变化从头开始，只更新元数据时继续原来的滚动。
        if (!same || text !== body) {
            reading.stop()
            viewport.position = 0
        }
        amount = rules.nextCount(opened ? amount : 0, client, app, same)
        messageId = key
        client = app
        title = sender
        body = text
        iconName = icon
        actionable = !!canOpen
        timeText = Qt.formatTime(new Date(), "HH:mm")
        // 3. 新正文做短距垂直轻推（Slot Roll），图标和发送人稳在原地。
        fade.stop()
        bodyText.opacity = 1
        bodyText.slideY = 0
        if (replace && Kirigami.Units.shortDuration > 0) {
            bodyText.opacity = 0.15
            bodyText.slideY = 7
            fade.start()
        }
        if ((!same || replace) && Kirigami.Units.shortDuration > 0) sweepAnim.restart()
        opened = true
        startReading()
    }
    /**
     * 胶囊展开后只播放一次。可用宽度改变时，按正文是否放得下切换静态计时与滚动。
     */
    function startReading() {
        // 1. 展开过程中不开始计时，收起后忽略待处理的布局变化。
        if (!opened || progress !== 1) return
        // 2. 静态摘要与滚动互斥，避免定时器在长消息读完前关闭预览。
        if (scrollable) {
            timeout.stop()
            staticDecay.stop()
            if (!reading.running) reading.start()
        } else {
            reading.stop()
            viewport.position = 0
            if (!inspecting) {
                timeout.restart()
                staticProgress = 1
                if (Kirigami.Units.shortDuration > 0) staticDecay.restart()
            }
        }
    }
    // 面板挪动或调整动画设置后，等本轮布局更新完再重新判断。
    onScrollableChanged: if (opened) Qt.callLater(startReading)
    /**
     * 隐藏预览，淡出完成后不保留通知文本。
     */
    function dismiss() {
        // 保留当前位置直到胶囊消失，避免收起时文字闪回开头。
        reading.stop()
        timeout.stop()
        staticDecay.stop()
        opened = false
    }
    onProgressChanged: {
        // 1. 从完全展开的第一帧开始停留。
        if (opened && progress === 1) startReading()
        // 2. 退出动画结束后清除摘要和悬停窗口里的消息。
        if (!opened && progress === 0) {
            viewport.position = 0
            title = ""
            body = ""
            messageId = null
            iconName = ""
            client = ""
        }
    }
    // 静态摘要离开后重新计时，滚动正文则由动画组在原位置暂停和恢复。
    onInspectingChanged: {
        if (inspecting) timeout.stop()
        else if (opened && !scrollable) timeout.restart()
    }
    ParallelAnimation {
        id: fade
        NumberAnimation {
            target: bodyText
            property: "opacity"
            from: 0.15
            to: 1
            duration: Math.round(Kirigami.Units.shortDuration * 1.1)
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: bodyText
            property: "slideY"
            from: 7
            to: 0
            duration: Math.round(Kirigami.Units.shortDuration * 1.25)
            easing.type: Easing.OutQuint
        }
    }
    NumberAnimation {
        id: staticDecay
        target: island
        property: "staticProgress"
        from: 1
        to: 0
        duration: island.displayTime
        paused: running && island.inspecting
    }
    SequentialAnimation {
        id: sweepAnim
        ScriptAction { script: island.arrivalSweep = 0 }
        PauseAnimation { duration: 70 }
        NumberAnimation {
            target: island
            property: "arrivalSweep"
            from: 0
            to: 1
            duration: 420
            easing.type: Easing.OutCubic
        }
    }
    Item {
        id: arrivalSheen
        anchors.fill: parent
        anchors.margins: 1
        z: 10
        enabled: false
        visible: sweepAnim.running
        clip: true
        Rectangle {
            width: Math.min(130, island.width * 0.50)
            height: island.height
            x: island.width - (island.width + width) * island.arrivalSweep
            opacity: Math.sin(Math.PI * island.arrivalSweep) * 0.42
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.5; color: Qt.tint(island.sheenAccent, "#a8ffffff") }
                GradientStop { position: 1; color: "transparent" }
            }
        }
        Rectangle {
            width: Math.min(130, island.width * 0.50)
            height: 2
            anchors.top: parent.top
            x: island.width - (island.width + width) * island.arrivalSweep
            opacity: Math.sin(Math.PI * island.arrivalSweep) * 0.62
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.5; color: Qt.tint(island.sheenAccent, "#c0ffffff") }
                GradientStop { position: 1; color: "transparent" }
            }
        }
    }
    // 底部极细阅读进度微光丝：悬停暂停时同步停住，结束后零开销。
    Rectangle {
        id: progressFilament
        objectName: "readingProgress"
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 2
        anchors.horizontalCenter: parent.horizontalCenter
        height: 1.5
        radius: 1
        readonly property real ratio: island.scrollable ? Math.max(0, 1 - viewport.position) : island.staticProgress
        width: Math.max(0, (island.width - island.height) * ratio)
        visible: island.opened && island.progress === 1 && width > 2
        color: Qt.alpha(Qt.tint(island.sheenAccent, "#a8ffffff"), 0.34)
        enabled: false
        z: 9
    }
    Timer { id: timeout; interval: island.displayTime; onTriggered: island.dismiss() }
    SequentialAnimation {
        id: reading
        paused: running && island.inspecting
        // 两个二次曲线与中间段的交界速度相同，长消息只延长匀速段。
        PauseAnimation { id: lead; duration: 1000 }
        NumberAnimation {
            target: viewport
            property: "position"
            from: 0
            to: island.rampPart
            duration: island.rampMs
            easing.type: Easing.InQuad
        }
        NumberAnimation {
            target: viewport
            property: "position"
            from: island.rampPart
            to: 1 - island.rampPart
            duration: island.travelMs - island.rampMs
        }
        NumberAnimation {
            target: viewport
            property: "position"
            from: 1 - island.rampPart
            to: 1
            duration: island.rampMs
            easing.type: Easing.OutQuad
        }
        PauseAnimation {
            id: tail
            duration: Math.max(1600, rules.displayMs(island.travelMs) - lead.duration - island.travelMs - island.rampMs)
        }
        onFinished: island.dismiss()
    }
    Item {
        id: line
        anchors.fill: parent
        // 展开时错峰浮现，收起时文字提前淡出避免被胶囊边缘硬切。
        opacity: island.opened
            ? Math.max(0, (island.progress - 0.50) / 0.50)
            : Math.max(0, (island.progress - 0.72) / 0.28)
        // 先给图标和时间留位，按标题与正文的自然宽度确定展开终点。
        readonly property real fixedWidth: icon.anchors.leftMargin + icon.width + sender.anchors.leftMargin
            + viewport.anchors.leftMargin + viewport.anchors.rightMargin
            + divider.width + divider.anchors.rightMargin + stamp.width + stamp.anchors.rightMargin
        readonly property real senderWidth: Math.min(sender.implicitWidth, island.limit * (island.body ? 0.27 : 0.60))
        readonly property real naturalWidth: fixedWidth + senderWidth + bodyText.implicitWidth
        readonly property real openSettle: island.opened ? (1 - Math.max(0, (island.progress - 0.60) / 0.40)) * 6 : 0
        Kirigami.Icon {
            id: icon
            anchors.left: parent.left
            anchors.leftMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            width: island.small ? 20 : 23
            height: width
            readonly property real iconReveal: Math.max(0, (island.progress - 0.48) / 0.52)
            scale: island.opened ? (0.86 + 0.14 * iconReveal) : 1
            source: island.iconName
            fallback: "notifications"
        }
        Material.GlassText {
            id: sender
            anchors.left: icon.right
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(line.senderWidth, Math.max(0, island.width - line.fixedWidth))
            text: island.title
            textFormat: Text.PlainText
            color: "white"
            elide: Text.ElideRight
            font.pixelSize: island.textSize
            transform: Translate { x: line.openSettle }
        }
        Item {
            id: viewport
            // 进度只由阅读动画写入。以展开后的距离为准，收起时末字不会跟着裁剪区加速
            property real position: 0
            readonly property real offset: position * island.overflow
            anchors.left: sender.right
            anchors.leftMargin: island.body ? 12 : 0
            anchors.right: divider.left
            anchors.rightMargin: 10
            height: parent.height
            clip: true
            // 只给可见的正文区域做透明遮罩，不为整条长消息分配纹理。
            layer.enabled: island.scrollable && island.progress === 1 && width > 0
                && GraphicsInfo.api !== GraphicsInfo.Software
            // 原生字形按整像素绘制，小数位移交给平滑采样的可见图层，首尾停下时对齐像素。
            layer.smooth: true
            transform: Translate {
                x: (viewport.layer.enabled ? Math.floor(viewport.offset) - viewport.offset : 0) + line.openSettle
            }
            layer.effect: MultiEffect {
                autoPaddingEnabled: false
                maskEnabled: true
                maskSource: fadeMask
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
            Material.GlassText {
                id: bodyText
                objectName: "bodyText"
                property real slideY: 0
                x: viewport.layer.enabled ? -Math.floor(viewport.offset) : -viewport.offset
                width: island.scrollable ? implicitWidth : Math.max(0, parent.width)
                anchors.verticalCenter: parent.verticalCenter
                text: island.body
                textFormat: Text.PlainText
                maximumLineCount: 1
                elide: island.scrollable ? Text.ElideNone : Text.ElideRight
                color: "#f6fbff"
                font.pixelSize: island.textSize
                transform: Translate { y: bodyText.slideY }
            }
        }
        Rectangle {
            id: fadeMask
            anchors.fill: viewport
            visible: false
            layer.enabled: viewport.layer.enabled
            // 仅在还有隐藏文字的一侧渐隐，首字和末字停下时保持完整
            readonly property real span: Math.max(1, Math.min(island.textSize, width / 4))
            readonly property real ratio: span / Math.max(4, width)
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: Qt.rgba(1, 1, 1, Math.max(0, 1 - viewport.offset / fadeMask.span)) }
                GradientStop { position: fadeMask.ratio; color: "white" }
                GradientStop { position: 1 - fadeMask.ratio; color: "white" }
                GradientStop { position: 1; color: Qt.rgba(1, 1, 1, Math.max(0, 1 - (island.overflow - viewport.offset) / fadeMask.span)) }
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
        Item {
            id: stamp
            // 调节提示只更新淡入进度，时间和条数保留原来的绑定与占位。
            property real meterProgress: 0
            anchors.right: parent.right
            anchors.rightMargin: island.compact ? 0 : 15
            visible: !island.compact
            width: island.compact ? 0 : Math.max(54, timestamp.implicitWidth)
            height: parent.height
            anchors.verticalCenter: parent.verticalCenter
            Material.GlassText {
                id: timestamp
                anchors.centerIn: parent
                opacity: Math.max(0, 1 - 2 * stamp.meterProgress)
                color: "#f0f9ff"
                text: island.amount > 1 ? island.amount + " 条" : island.timeText
                font.pixelSize: island.textSize - 1
            }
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
            Material.GlassText {
                id: detail
                objectName: "messageDetail"
                width: Math.max(0, detailView.width - 9)
                text: island.title + (island.body ? "\n" + island.body : "")
                textFormat: Text.PlainText
                Kirigami.Theme.colorSet: Kirigami.Theme.Tooltip
                color: Kirigami.Theme.textColor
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
            // 悬停暂停滚动时支持滚轮横向拨动长消息，无需干等动画结束。
            onWheel: function(wheel) {
                if (!island.scrollable || !island.inspecting || island.overflow <= 0) return
                const delta = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y : wheel.angleDelta.x
                if (delta === 0) return
                viewport.position = Math.max(0, Math.min(1,
                    viewport.position - delta / Math.max(160, island.overflow * 2.2)))
                wheel.accepted = true
            }
        }
    }
}
