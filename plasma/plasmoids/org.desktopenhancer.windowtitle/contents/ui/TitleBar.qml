pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import org.kde.kirigami as Kirigami
import org.kde.plasma.components as Controls
import "core" as Core

Item {
    id: bar
    required property string caption
    required property var iconSource
    required property int fontSize
    required property int iconSize
    required property bool allowClose
    required property bool allowMaximize
    required property bool allowWheel
    signal gesture(int action)

    /**
     * 窗口模型只在本屏目标更换时递增序号，同一窗口改标题或图标不会触发切换。
     */
    property int windowRevision: 0
    /**
     * 当前已经绘制的窗口序号，首次加载时直接显示标题。
     */
    property int displayedRevision: -1
    /**
     * 两层共用同一条时间曲线，1 表示新标题完全可见。
     */
    property real progress: 1
    /**
     * 过渡时长跟随 Plasma 动画速度，单位为毫秒，系统关闭动画时为零。
     */
    property int transitionDuration: Math.round(Kirigami.Units.shortDuration * 1.5)
    /**
     * 分段玻璃已展开的文字区宽度，单位为逻辑像素。独立安装时始终显示完整标题
     */
    property real exposedWidth: width
    /**
     * 组件隐藏、关闭或尚未取得面板高度时直接显示最新状态。
     */
    readonly property bool canAnimate: visible && enabled && height > 0 && transitionDuration > 0
    // 中途关闭时结束过渡并释放旧内容，避免下次显示时闪回。
    onCanAnimateChanged: if (!canAnimate && reveal.running) reveal.complete()
    clip: true
    implicitWidth: incoming.implicitWidth

    // 同一条模型通知可能更新三个绑定，合并到本轮事件末，再读取完整标题和图标。
    onCaptionChanged: Qt.callLater(syncTitle)
    onIconSourceChanged: Qt.callLater(syncTitle)
    onWindowRevisionChanged: Qt.callLater(syncTitle)
    Component.onCompleted: syncTitle()

    /**
     * 窗口切换时保留旧标题淡出。连续切换时保留较清晰的一层，避免短暂闪回中间窗口。
     */
    function syncTitle() {
        // 1. 只有本屏换窗才启动过渡。上一轮刚开始时直接换入最新标题，保持旧层连续淡出。
        if (canAnimate && displayedRevision >= 0 && displayedRevision !== windowRevision
                && (!reveal.running || progress >= 0.5)) {
            outgoing.caption = incoming.caption
            outgoing.iconSource = incoming.iconSource
            reveal.restart()
        }

        // 2. 同窗进度、文件名等变化只更新内容，布局宽度始终使用新标题。
        displayedRevision = windowRevision
        incoming.caption = caption
        incoming.iconSource = iconSource
    }

    NumberAnimation {
        id: reveal
        target: bar
        property: "progress"
        from: 0
        to: 1
        duration: bar.transitionDuration
        easing.type: Easing.OutCubic
        // 淡出后释放旧图标和标题，避免界面闲置时保留上一窗口的内容。
        onFinished: {
            outgoing.caption = ""
            outgoing.iconSource = ""
        }
    }

    // 两层只在组件内部纵向滑动 4 个逻辑像素，手势区域保持不动。
    Item {
        width: bar.exposedWidth
        height: bar.height
        clip: width < bar.width
        TitleLine {
            id: outgoing
            objectName: "outgoingTitle"
            y: -4 * bar.progress
            opacity: 1 - bar.progress
            visible: opacity > 0
        }
        TitleLine {
            id: incoming
            objectName: "incomingTitle"
            y: 4 * (1 - bar.progress)
            opacity: bar.progress
        }
    }

    component TitleLine: Item {
        id: row
        /**
         * 每层的文字和图标都由 syncTitle 成对更新，旧层仅保留到淡出完成。
         */
        property string caption
        property var iconSource: ""
        width: bar.width
        height: bar.height
        implicitWidth: Math.ceil(iconSlot.width + label.anchors.leftMargin + label.implicitWidth)
        Item {
            id: iconSlot
            height: parent.height
            width: bar.iconSize > 0 && row.iconSource ? height : 0
            Kirigami.Icon {
                anchors.centerIn: parent
                width: Math.min(bar.iconSize, parent.width)
                height: width
                source: row.iconSource
            }
        }
        Controls.Label {
            id: label
            anchors.left: iconSlot.right
            anchors.leftMargin: iconSlot.width > 0 ? 4 : 0
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: row.caption
            font.pixelSize: bar.fontSize
            elide: GraphicsInfo.api === GraphicsInfo.Software ? Text.ElideRight : Text.ElideNone
            maximumLineCount: 1

            // 只有超宽标题需要离屏蒙版，软件渲染时保留省略号。
            layer.enabled: row.visible && width > 0 && implicitWidth > width && elide === Text.ElideNone
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: fadeMask
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
        }
        Rectangle {
            id: fadeMask
            anchors.fill: label
            visible: false
            layer.enabled: label.layer.enabled
            gradient: Gradient {
                orientation: Gradient.Horizontal
                // 渐隐限制在末尾 24 像素内，空间较窄时仍保留前半段文字。
                GradientStop { position: Math.max(0.5, 1 - 24 / Math.max(1, fadeMask.width)); color: "white" }
                GradientStop { position: 1; color: "transparent" }
            }
        }
    }

    // 限制连续滚动的触发频率，避免一次触控板手势操作多个窗口。
    Timer { id: cooldown; interval: 200 }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        onClicked: mouse => {
            if (bar.allowClose && mouse.button === Qt.MiddleButton)
                bar.gesture(Core.WindowTitle.Close)
        }
        onDoubleClicked: mouse => {
            if (bar.allowMaximize && mouse.button === Qt.LeftButton)
                bar.gesture(Core.WindowTitle.Maximize)
        }
        onWheel: wheel => {
            if (!bar.allowWheel || cooldown.running) return
            const delta = wheel.angleDelta.y || wheel.angleDelta.x
            if (Math.abs(delta) < 80) return
            cooldown.start()
            if (wheel.modifiers & Qt.ControlModifier)
                bar.gesture(delta > 0 ? Core.WindowTitle.Expand : Core.WindowTitle.Restore)
            else
                bar.gesture(delta > 0 ? Core.WindowTitle.Cycle : Core.WindowTitle.Lower)
        }
    }
}
