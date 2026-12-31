pragma ComponentBehavior: Bound
import QtQuick
import "../../../../../desktop-enhancer/glass" as Material
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami

Item {
    id: status
    required property Item anchorItem
    required property Island preview
    // 主屏面板在非编辑状态才允许接管时钟左键。
    required property bool available
    // 由自定义列表同步未读数，关闭弹窗不改变计数
    property int unread: 0
    // 最新未读来源类型："chat" 使用柔和暖色，"system" 使用主题/壁纸色
    property string unreadTone: "system"
    // 原生免打扰（专注模式）状态
    property bool inhibited: false
    signal requestCenter()

    visible: available && !!anchorItem?.visible && preview.progress === 0
    width: preview.clockWidth
    height: preview.small ? 26 : 28
    x: preview.edge - width
    y: parent ? Math.round((parent.height-height)/2) : 0

    // 独立回退模式下同样根据壁纸主色自动避开相近色相。
    function contrastUnreadColor(bg: color, tone: string, isInhibited: bool): color {
        let h = isInhibited ? 252 : (tone === "chat" ? 16 : 208)
        const s = isInhibited ? 0.72 : (tone === "chat" ? 0.78 : 0.76)
        const l = isInhibited ? 0.58 : (tone === "chat" ? 0.56 : 0.54)
        if (bg.a > 0 && bg.hslSaturation > 0.14 && bg.hslHue >= 0) {
            const bgHue = bg.hslHue * 360
            const dist = (a, b) => Math.min(Math.abs(a - b), 360 - Math.abs(a - b))
            if (dist(h, bgHue) < 65) {
                const candidates = isInhibited ? [172, 316] : (tone === "chat" ? [176, 332] : [34, 326])
                h = dist(candidates[0], bgHue) >= dist(candidates[1], bgHue) ? candidates[0] : candidates[1]
            }
        }
        return Qt.hsla(h / 360, s, l, 1)
    }

    // 在原时钟文字后添加底色，保留当前字体、时间格式和秒数更新。
    Material.LiquidGlass {
        id: fallbackGlass
        parent: status.anchorItem ?? status
        anchors.centerIn: parent
        visible: !status.preview.glassFace && status.available && !!status.anchorItem?.visible && opacity > 0
        opacity: status.visible && (status.unread > 0 || status.inhibited) ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: Math.round(Kirigami.Units.shortDuration * 1.5); easing.type: Easing.InOutSine }
        }
        width: status.width
        height: status.height
        readonly property color semanticColor: status.contrastUnreadColor(
            wallpaperAccent, status.unreadTone, status.unread === 0 && status.inhibited)
        tint: status.unread > 0
            ? Qt.alpha(semanticColor, 0.52)
            : (status.inhibited ? Qt.alpha(semanticColor, 0.40) : "transparent")
        z: -0.5
        Rectangle {
            x: 5
            anchors.verticalCenter: parent.verticalCenter
            width: 5
            height: 5
            radius: 2.5
            color: Qt.tint(fallbackGlass.semanticColor, "#90ffffff")
            border.width: 1
            border.color: Qt.alpha("#081018", 0.35)
            visible: status.unread > 0 || status.inhibited
        }
    }
    // 提示窗口由 Plasma 在顶栏外定位，避免落入顶栏玻璃反色区或被面板裁切。
    PlasmaCore.ToolTipArea {
        id: tip
        objectName: "unreadTip"
        anchors.fill: parent
        active: status.visible && (status.unread > 0 || status.inhibited)
        location: PlasmaCore.Types.TopEdge
        mainText: status.inhibited && status.unread > 0
            ? qsTr("专注免打扰 · %1 条未读，点击查看").arg(status.unread)
            : (status.inhibited
                ? qsTr("专注免打扰已开启，中键管理")
                : qsTr("%1 条未读通知，点击查看消息").arg(status.unread))
        // 中键随时查看未读列表，无未读时左键仍由原日历处理。
        MouseArea {
            id: hit
            anchors.fill: parent
            acceptedButtons: status.unread > 0 ? Qt.LeftButton | Qt.MiddleButton : Qt.MiddleButton
            cursorShape: Qt.PointingHandCursor
            onClicked: status.requestCenter()
        }
    }
}
