pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami
import "core" as Core
import "../../../../../desktop-enhancer/glass" as Material
import "../../../../../desktop-enhancer/glass/palette" as Palette

// 在时钟上方绘制，不修改时钟的布局、日历和未读消息入口。
Item {
    id: meter
    objectName: "clockMeter"
    required property Item anchorItem
    required property int margin
    parent: anchorItem?.parent?.parent ?? null
    readonly property Item status: parent?.children.find(
        item => item?.objectName === "messageIslandClock") ?? null
    // 消息岛留出时间栏时，图标和数值直接在该栏绘制，不创建第二个提示窗口。
    readonly property Item inlineSlot: status?.preview?.meterSlot ?? null
    readonly property bool available: !!anchorItem?.visible && !!anchorItem?.Window.window?.visible
        && anchorItem.height >= 20 && clockWidth >= 100 && edge > 110
        && (!!inlineSlot || (!status?.preview?.opened && !(status?.preview?.progress > 0)))
    readonly property real clockWidth: (anchorItem?.width ?? 0) + 2 * margin
    readonly property real edge: anchorItem?.parent ? anchorItem.parent.x + anchorItem.x + anchorItem.width + margin : 0
    // 只在时钟左侧的空隙内展开，不遮挡标题与启动器
    readonly property real capacity: anchorItem?.children.find(
        item => item?.objectName === "panelClockGlass" && item.visible)?.capacity ?? (edge - 8)
    readonly property bool compact: margin === 12
    // 与活动任务共用本屏主色，壁纸还未就绪时使用系统选中色。
    readonly property color accent: {
        const base = Palette.Wallpaper.accent(Screen.name)
        return base.a > 0 ? base : Kirigami.Theme.highlightColor
    }
    property real progress: hold.running && available ? 1 : 0
    property string icon: ""
    property string displayName: ""
    property int percent: 0
    property int maximum: 100

    // 消息收起、空间不足或顶栏隐藏时，不把旧数值带回普通时钟。
    onAvailableChanged: {
        if (!available) {
            hold.stop()
            icon = ""
        }
    }
    Timer { id: hold; interval: 1300 }
    Binding {
        when: !!meter.inlineSlot
        target: meter.inlineSlot
        property: "meterProgress"
        value: meter.visible ? meter.progress : 0
    }
    Core.PanelOsd {
        onPresented: popup => meter.present(popup)
    }

    /**
     * 仅接管扬声器和单个屏幕的亮度，保留原生多屏合并提示及其他系统提示。
     * @param popup Plasma 已准备显示的提示窗口，缺失必要属性时保持原样
     */
    function present(popup: QtObject): void {
        // 1. 静音走文字提示，音量和亮度走进度提示。播放器自己的调节带有应用名称。
        const muted = popup.icon === "audio-volume-muted" && popup.showingProgress === false
        const volume = /^audio-volume-(low|medium|high(-warning|-danger)?)$/.test(popup.icon)
            && !popup.osdAdditionalText
        const brightness = popup.icon === "video-display-brightness"
        const level = (volume || brightness) && popup.showingProgress === true
            && Number.isFinite(popup.osdValue) && popup.osdMaxValue > 0
        if (!available || (!muted && !level)) {
            hold.stop()
            return
        }

        // 2. 连按只更新当前数值和停留时间，系统的超时与多屏亮度合并逻辑继续运行。
        icon = popup.icon
        displayName = brightness ? (popup.osdAdditionalText ?? "") : ""
        maximum = muted ? 100 : popup.osdMaxValue
        percent = muted ? 0 : Math.max(0, Math.min(maximum, popup.osdValue))
        hold.restart()
        popup.visible = false
    }

    // 右端固定在时钟边缘，向左展开，避开右侧的任务图标。
    enabled: false
    visible: available && icon !== "" && progress > 0
    z: 9997
    width: clockWidth + progress * Math.max(0, Math.min(capacity, 212 + Math.min(label.implicitWidth, 96)) - clockWidth)
    height: anchorItem?.height ?? 0
    x: edge - width
    y: parent ? Math.round((parent.height - height) / 2) : 0
    opacity: Math.min(1, progress * 1.7)
    Behavior on progress {
        enabled: meter.available && Kirigami.Units.shortDuration > 0
        NumberAnimation {
            duration: Math.round(Kirigami.Units.shortDuration * (meter.inlineSlot ? 1 : 1.5))
            easing.type: Easing.OutCubic
        }
    }

    Item {
        // 调节期间只借用消息右侧，不移动发送人、正文和点击区域。
        parent: meter.inlineSlot ?? meter
        visible: meter.visible
        enabled: false
        anchors.fill: parent
        anchors.leftMargin: meter.inlineSlot ? 0 : 11
        anchors.rightMargin: meter.inlineSlot ? 0 : 11
        opacity: meter.inlineSlot ? Math.max(0, 2 * meter.progress - 1) : meter.progress
        transform: Translate { y: (1 - meter.progress) * (meter.inlineSlot ? 2 : 6) }
        // 直接绘制浅色轮廓，主题包缺少静音或超额音量图标时仍然可辨。
        Item {
            id: symbol
            anchors.verticalCenter: parent.verticalCenter
            width: meter.inlineSlot ? 14 : meter.compact ? 16 : 18
            height: width
            Shape {
                anchors.centerIn: parent
                width: 24
                height: 24
                scale: symbol.width / 24
                ShapePath {
                    fillColor: "transparent"
                    strokeColor: "white"
                    strokeWidth: 2
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    PathSvg {
                        path: {
                            if (meter.icon === "video-display-brightness")
                                return "M7.5 12a4.5 4.5 0 1 0 9 0a4.5 4.5 0 1 0 -9 0 M12 1v3m0 16v3 M1 12h3m16 0h3 M4 4l2 2m12 12 2 2 M20 4l-2 2 M6 18l-2 2"
                            const speaker = "M3 9h4l5-5v16l-5-5H3z"
                            if (meter.percent === 0) return speaker + " M16 9l6 6m0-6l-6 6"
                            return speaker + (meter.percent <= 25 ? " M16 8q4 4 0 8" : " M16 8q4 4 0 8 M19 5q6 7 0 14")
                        }
                    }
                }
            }
        }
        Material.GlassText {
            id: label
            anchors.left: symbol.right
            anchors.leftMargin: 7
            anchors.verticalCenter: parent.verticalCenter
            text: meter.displayName
            textFormat: Text.PlainText
            font.pixelSize: 12
            color: "white"
            width: meter.inlineSlot ? 0 : Math.max(0, Math.min(implicitWidth, 96, meter.width - 128))
            visible: width > 0
            elide: Text.ElideMiddle
        }
        Rectangle {
            anchors.left: meter.inlineSlot ? symbol.right : label.right
            anchors.leftMargin: meter.inlineSlot ? 4 : label.width ? 7 : 0
            anchors.right: meter.inlineSlot ? parent.right : number.left
            anchors.rightMargin: meter.inlineSlot ? 0 : 8
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: meter.inlineSlot ? 8 : 0
            height: meter.inlineSlot ? 3 : 5
            radius: height / 2
            color: Qt.tint(meter.accent, "#80000000")
            Rectangle {
                height: parent.height
                radius: parent.radius
                // 仅放大音量超过 100% 时使用警示色。
                color: meter.percent > 100 ? "#ffad75" : Qt.tint(meter.accent, "#80ffffff")
                width: parent.width * meter.percent / meter.maximum
                Behavior on width {
                    enabled: meter.progress === 1 && Kirigami.Units.shortDuration > 0
                    NumberAnimation { duration: Kirigami.Units.veryShortDuration; easing.type: Easing.OutCubic }
                }
            }
        }
        Material.GlassText {
            id: number
            objectName: "meterPercent"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: meter.inlineSlot ? -2 : 0
            text: meter.percent + "%"
            font.pixelSize: meter.inlineSlot || meter.compact ? 12 : 13
            font.features: ({"tnum": 1})
            color: "white"
        }
    }
}
