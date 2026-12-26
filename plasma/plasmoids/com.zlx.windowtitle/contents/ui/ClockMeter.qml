pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami
import "core" as Core
import "../../../../../desktop-enhancer/glass" as Material

// 在时钟上方绘制，不修改时钟的布局、日历和未读消息入口。
Item {
    id: meter
    objectName: "clockMeter"
    required property Item anchorItem
    required property int margin
    parent: anchorItem?.parent?.parent ?? null
    readonly property Item status: parent?.children.find(
        item => item.objectName === "messageIslandClock") ?? null
    readonly property bool available: !!anchorItem?.visible && !!anchorItem?.Window.window?.visible
        && anchorItem.height >= 20 && clockWidth >= 100 && edge > 110
        && !status?.preview?.opened && !(status?.preview?.progress > 0)
    readonly property real clockWidth: (anchorItem?.width ?? 0) + 2 * margin
    readonly property real edge: anchorItem?.parent ? anchorItem.parent.x + anchorItem.x + anchorItem.width + margin : 0
    // 只在时钟左侧的空隙内展开，不遮挡标题与启动器
    readonly property real capacity: anchorItem?.children.find(
        item => item.objectName === "panelClockGlass" && item.visible)?.capacity ?? (edge - 8)
    readonly property bool compact: margin === 12
    property real progress: hold.running && available ? 1 : 0
    property string icon: ""
    property string displayName: ""
    property int percent: 0
    property int maximum: 100

    // 消息预览优先，结束后不再重播过期的调节提示。
    onAvailableChanged: {
        if (!available) {
            hold.stop()
            icon = ""
        }
    }
    Timer { id: hold; interval: 1300 }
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
        NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
    }

    Item {
        anchors.fill: parent
        anchors.leftMargin: 11
        anchors.rightMargin: 11
        opacity: meter.progress
        transform: Translate { y: (1 - meter.progress) * 6 }
        // 直接绘制浅色轮廓，主题包缺少静音或超额音量图标时仍然可辨。
        Item {
            id: symbol
            anchors.verticalCenter: parent.verticalCenter
            width: meter.compact ? 16 : 18
            height: width
            Shape {
                anchors.centerIn: parent
                width: 24
                height: 24
                scale: symbol.width / 24
                ShapePath {
                    fillColor: "transparent"
                    strokeColor: "#fff6fb"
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
            color: "#fff6fb"
            width: Math.max(0, Math.min(implicitWidth, 96, meter.width - 128))
            elide: Text.ElideMiddle
        }
        Rectangle {
            anchors.left: label.right
            anchors.leftMargin: label.width ? 7 : 0
            anchors.right: number.left
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            height: 5
            radius: 2.5
            color: "#625260"
            Rectangle {
                height: parent.height
                radius: parent.radius
                color: meter.percent > 100 ? "#ffad75" : "#f1adcc"
                width: parent.width * meter.percent / meter.maximum
                Behavior on width {
                    enabled: meter.progress === 1 && Kirigami.Units.shortDuration > 0
                    NumberAnimation { duration: Kirigami.Units.veryShortDuration; easing.type: Easing.OutCubic }
                }
            }
        }
        Material.GlassText {
            id: number
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: meter.percent + "%"
            font.pixelSize: meter.compact ? 12 : 13
            font.features: ({"tnum": 1})
            color: "#fff6fb"
        }
    }
}
