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

    // 在原时钟文字后添加底色，保留当前字体、时间格式和秒数更新。
    Material.LiquidGlass {
        parent: status.anchorItem ?? status
        anchors.centerIn: parent
        visible: !status.preview.glassFace && status.available && !!status.anchorItem?.visible && opacity > 0
        opacity: status.visible && (status.unread > 0 || status.inhibited) ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: Math.round(Kirigami.Units.shortDuration * 1.5); easing.type: Easing.InOutSine }
        }
        width: status.width
        height: status.height
        tint: status.unread > 0
            ? (status.unreadTone === "chat"
                ? Qt.alpha("#e8845c", 0.48)
                : Qt.alpha(selectionColor(1, Kirigami.Theme.highlightColor), 0.50))
            : (status.inhibited ? Qt.alpha("#7b6cf6", 0.36) : "transparent")
        z: -0.5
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
