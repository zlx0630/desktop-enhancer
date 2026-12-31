pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// 复用 Plasma 的悬停信号，柔光放在胶囊和任务网格之间，不接收输入。
Shape {
    id: glow
    objectName: "taskHoverGlow"
    // 任务委托由 Plasma 提供，包含普通 Item 没有的 containsMouse、model 和 tasksRoot。
    required property var task
    required property Item taskList
    required property color accent
    enabled: false
    z: (taskList?.z ?? 0) - 0.5

    // Plasma 6.8 的徽标、进度和音量控件与应用图标同属一个任务。只缩放 iconBox 内的图标。
    readonly property Item iconBox: task?.children.find(
        child => child instanceof Loader && typeof child.adjustMargin === "function") ?? null
    readonly property Item icon: iconBox?.children.find(child => child instanceof Kirigami.Icon) ?? null
    readonly property Item frame: task?.children.find(
        child => child.imagePath === "widgets/tasks" && child.isHovered !== undefined) ?? null
    // 任务下沿标记在父容器中的纵坐标。负值表示仍用 Plasma 的主题底图。
    property int markerY: -1
    // 只有本屏当前窗口展开短线，显示桌面时退回运行点
    property bool selected: false
    // 保留启动、紧急提醒和原生拖动的状态，不改进度层、图标或点击区域。
    readonly property bool marked: markerY >= 0 && !!task?.visible && task.width >= 16 && !!frame
        && !!(task.model?.IsWindow || task.model?.IsGroupParent) && !task.model.IsLauncher
        && !task.model.IsStartup && !task.tasksRoot?.dragSource
        && (frame.basePrefix === "normal" || frame.basePrefix === "minimized" || frame.basePrefix === "focus")
    // 同一任务组用两点表示，保留系统原有的分组规则
    readonly property bool grouped: !!task?.model?.IsGroupParent || (task?.model?.ChildCount ?? 0) > 1
    readonly property Item groupArrow: grouped ? (task?.children.find(
        child => child.imagePath === "widgets/tasks" && child.elementId === "group-expander-top") ?? null) : null
    Binding {
        target: glow.frame
        property: "opacity"
        when: glow.marked
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: glow.groupArrow
        property: "opacity"
        when: glow.marked && !!glow.groupArrow
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 运行点独立于悬停柔光，位于图标下层。亮色笔画由现有玻璃着色器按该段的实际亮度转换。
    Rectangle {
        id: mark
        objectName: "taskStatusMark"
        parent: glow.parent
        enabled: false
        visible: glow.marked
        z: glow.z + 0.25
        // 0 为静止的运行点，1 为当前任务的短线；反向切换时从当前宽度直接折返
        property real emphasis: glow.selected ? 1 : 0
        Behavior on emphasis {
            enabled: glow.initialized && glow.marked && Kirigami.Units.shortDuration > 0
            NumberAnimation {
                duration: Math.round(Kirigami.Units.shortDuration * 1.25)
                easing.type: glow.selected ? Easing.OutBack : Easing.OutCubic
                easing.overshoot: 0.75
            }
        }
        width: 3 + (glow.grouped ? 3 : 10) * emphasis
        height: 3
        radius: height / 2
        x: Math.round(glow.x + glow.width / 2 - (glow.grouped ? width + 1.5 : width / 2))
        y: glow.markerY
        color: Qt.tint(glow.accent, "#c0ffffff")
        opacity: (glow.minimized ? 0.35 : 0.48) + (glow.minimized ? 0.65 : 0.52) * emphasis
        Rectangle {
            visible: glow.grouped
            x: mark.width + 3
            width: mark.width
            height: mark.height
            radius: mark.radius
            color: mark.color
        }
    }
    readonly property bool hovered: !!icon && !!task?.visible && !!task.containsMouse
        && !task.model?.IsStartup && !task.tasksRoot?.dragSource
    // 启动中尚无窗口的应用图标柔和轻跳 4px，窗口出现后立即归位（不改动 icon.scale）。
    readonly property bool launching: !!iconBox && !!task?.visible && !!task.model?.IsStartup
        && !showingDesktop && !task.tasksRoot?.dragSource && Kirigami.Units.shortDuration > 0
    property real hopOffset: 0
    SequentialAnimation {
        running: glow.launching
        loops: Animation.Infinite
        NumberAnimation { target: glow; property: "hopOffset"; from: 0; to: -4; duration: 300; easing.type: Easing.OutQuad }
        NumberAnimation { target: glow; property: "hopOffset"; from: -4; to: 0; duration: 280; easing.type: Easing.InQuad }
        PauseAnimation { duration: 160 }
        onStopped: glow.hopOffset = 0
    }
    Binding {
        target: glow.iconBox
        property: "anchors.verticalCenterOffset"
        when: !!glow.iconBox && glow.hopOffset !== 0
        value: glow.hopOffset
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 观察 Plasma 现有的鼠标左键处理器，菜单、拖动和点击仍由任务管理器接收。
    property TapHandler primaryTap: null
    onTaskChanged: primaryTap = task?.data.find(item => item instanceof TapHandler
        && item.acceptedButtons === Qt.LeftButton && (item.acceptedDevices & PointerDevice.Mouse)) ?? null
    readonly property bool pressed: hovered && !showingDesktop && !!primaryTap?.pressed
        && Kirigami.Units.shortDuration > 0
    // 仅按住时压低图标，松开时短暂回弹。取消悬停或开始拖动则立即卸力。
    property real pressure: pressed ? 1 : 0
    Behavior on pressure {
        enabled: glow.hovered && !glow.showingDesktop && Kirigami.Units.shortDuration > 0
        NumberAnimation {
            duration: Math.round(Kirigami.Units.shortDuration * (glow.pressed ? 0.62 : 1.5))
            easing.type: glow.pressed ? Easing.OutCubic : Easing.OutBack
            easing.overshoot: 1.15
        }
    }
    /**
     * 任务从最小化恢复时通知本屏选中底图，不改变焦点
     */
    signal restored()
    /**
     * 初次创建委托只读取状态，防止面板重载或任务增减时误播收起动画
     */
    property bool initialized: false
    readonly property bool minimized: !!task?.model?.IsMinimized
    /**
     * 仅响应仍在当前面板上显示的窗口，拖动或展示桌面时取消反馈
     */
    property bool showingDesktop: false
    readonly property bool reactive: initialized && !!icon && !!task?.visible && !showingDesktop
        && !task.tasksRoot?.dragSource && !task.model?.IsLauncher && !task.model?.IsStartup
        && Kirigami.Units.shortDuration > 0
    /**
     * 收起末段由落点动画写入的缩小比例，取消或结束后归零
     */
    property real compression: 0
    Component.onCompleted: initialized = true
    onReactiveChanged: if (!reactive) landing.stop()
    onMinimizedChanged: {
        // 1. 反向还原时先撤销尚未落下的按压，避免图标在窗口展开后又缩小。
        landing.stop()
        if (!reactive) return
        // 2. 最小化在末段轻压图标，恢复时让选中底图从图标中心铺开。
        if (minimized) landing.start()
        else restored()
    }
    SequentialAnimation {
        id: landing
        PauseAnimation { duration: Math.round(Kirigami.Units.shortDuration * 1.2) }
        NumberAnimation {
            target: glow; property: "compression"; to: 0.085
            duration: Math.round(Kirigami.Units.shortDuration * 0.65)
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: glow; property: "compression"; to: 0
            duration: Kirigami.Units.shortDuration
            easing.type: Easing.OutCubic
        }
        onStopped: glow.compression = 0
    }
    visible: !!task && opacity > 0
    opacity: hovered ? 1 : 0
    Behavior on opacity {
        enabled: Kirigami.Units.shortDuration > 0 && !glow.task?.tasksRoot?.dragSource
        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
    }
    Binding {
        target: glow.icon
        property: "scale"
        when: !!glow.icon && (glow.visible || glow.compression > 0)
        value: (1 + 0.1 * glow.opacity) * (1 - glow.compression) * (1 - 0.11 * glow.pressure)
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 保留原生最小化、活动及提醒底图，只替换鼠标悬停绘制。
    Binding {
        target: glow.frame
        property: "isHovered"
        when: !!glow.frame && glow.hovered
        value: false
        restoreMode: Binding.RestoreBindingOrValue
    }

    // 将径向渐变以底边为轴压成椭圆，光晕始终收在任务单元格内。
    width: Math.min(task?.width ?? 0, task?.height ?? 0)
    height: width
    x: (taskList?.x ?? 0) + (task?.x ?? 0) + ((task?.width ?? 0) - width) / 2
    y: (taskList?.y ?? 0) + (task?.y ?? 0) + (task?.height ?? 0) - height - 1
    transform: Scale { origin.y: glow.height; yScale: 0.42 + 0.16 * glow.pressure }
    ShapePath {
        strokeWidth: -1
        fillGradient: RadialGradient {
            centerX: glow.width / 2
            centerY: glow.height / 2
            focalX: centerX
            focalY: centerY
            centerRadius: glow.width / 2
            GradientStop { position: 0; color: Qt.alpha(glow.accent, 0.54) }
            GradientStop { position: 0.55; color: Qt.alpha(glow.accent, 0.22) }
            GradientStop { position: 1; color: Qt.alpha(glow.accent, 0) }
        }
        PathRectangle { width: glow.width; height: glow.height }
    }
}
