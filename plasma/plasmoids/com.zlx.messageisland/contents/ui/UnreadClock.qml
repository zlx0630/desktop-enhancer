pragma ComponentBehavior: Bound
import QtQuick
import "../../../../../desktop-enhancer/glass" as Material
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami

Item {
    id: status
    required property Item anchorItem
    required property Island preview
    // 主屏面板在非编辑状态才允许接管时钟左键。
    required property bool available
    // 由自定义列表同步未读数，关闭弹窗不改变计数
    property int unread: 0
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
        opacity: status.visible && status.unread > 0 ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: Math.round(Kirigami.Units.shortDuration * 1.5); easing.type: Easing.InOutSine }
        }
        width: status.width
        height: status.height
        tint: Qt.alpha(selectionColor(1, Kirigami.Theme.highlightColor), 0.54)
        z: -0.5
    }
    // 中键随时查看未读列表，无未读时左键仍由原日历处理。
    MouseArea {
        id: hit
        anchors.fill: parent
        acceptedButtons: status.unread > 0 ? Qt.LeftButton | Qt.MiddleButton : Qt.MiddleButton
        cursorShape: Qt.PointingHandCursor
        hoverEnabled: status.unread > 0
        onClicked: status.requestCenter()
        Controls.ToolTip.visible: containsMouse && status.visible && status.unread > 0
        Controls.ToolTip.delay: 450
        Controls.ToolTip.text: qsTr("%1 条未读通知，点击查看消息").arg(status.unread)
    }
}
